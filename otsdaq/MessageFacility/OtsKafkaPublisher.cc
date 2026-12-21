#include "otsdaq/MessageFacility/OtsKafkaPublisher.h"
#include "otsdaq/Macros/CoutMacros.h"
#include "otsdaq/Macros/StringMacros.h"
#include "otsdaq/MessageFacility/MessageFacility.h"

#ifdef OTS_HAVE_RDKAFKA
#include <librdkafka/rdkafka.h>
#endif

#include <unistd.h>  //for gethostname, getpid
#include <algorithm>
#include <atomic>
#include <cctype>   //for tolower
#include <cstdio>   //for snprintf
#include <cstdlib>  //for getenv
#include <sstream>

using namespace ots;

#undef __MF_SUBJECT__
#define __MF_SUBJECT__ "OtsKafka"

const int    OtsKafkaPublisher::RECORD_VERSION                 = 1;
const time_t OtsKafkaPublisher::DEDUP_WINDOW_S                 = 60;
const time_t OtsKafkaPublisher::RATE_WINDOW_S                  = 10;
const size_t OtsKafkaPublisher::RATE_WINDOW_MAX_RECORDS        = 100;
const size_t OtsKafkaPublisher::RATE_WINDOW_MAX_ACTION_RECORDS = 1000;
const size_t OtsKafkaPublisher::MAX_MESSAGE_SIZE               = 8000;
const size_t OtsKafkaPublisher::MAX_PARAMETER_SIZE             = 2000;
const size_t OtsKafkaPublisher::MAX_PARAMETERS_SIZE            = 6000;

namespace
{
/// set when the publisher instance is destroyed at process exit, so that late callers
///	(e.g. a logbook entry from a destructor) do not use the destroyed instance.
///	Note: a trivially destructible namespace-scope atomic, so it is valid during all of
///	static destruction.
std::atomic<bool> publisherDestroyed(false);

//==============================================================================
std::string getEnvString(const char* name)
{
	const char* env = getenv(name);
	return env ? env : "";
}  // end getEnvString()

//==============================================================================
/// splits CSV, trims spaces, drops empty entries
std::vector<std::string> splitCSV(const std::string& csv)
{
	std::vector<std::string> retVec;
	std::stringstream        ss(csv);
	std::string              entry;
	while(std::getline(ss, entry, ','))
	{
		size_t first = entry.find_first_not_of(" \t");
		size_t last  = entry.find_last_not_of(" \t");
		if(first == std::string::npos)
			continue;
		retVec.push_back(entry.substr(first, last - first + 1));
	}
	return retVec;
}  // end splitCSV()

#ifdef OTS_HAVE_RDKAFKA
//==============================================================================
/// delivery report callback, called from poll() for every produced record
void deliveryReportCallback(rd_kafka_t* /*rk*/,
                            const rd_kafka_message_t* rkmessage,
                            void*                     opaque)
{
	OtsKafkaPublisher* publisher = (OtsKafkaPublisher*)opaque;
	if(rkmessage->err)
	{
		++publisher->deliveryFailedCount_;
		publisher->lastKafkaError_ = rd_kafka_err2str(rkmessage->err);
	}
	else
		++publisher->deliveredCount_;
}  // end deliveryReportCallback()

//==============================================================================
/// error callback, called from poll(), e.g. when all brokers are down
void errorCallback(rd_kafka_t* /*rk*/, int /*err*/, const char* reason, void* opaque)
{ ((OtsKafkaPublisher*)opaque)->lastKafkaError_ = reason; }  // end errorCallback()

//==============================================================================
/// log callback, to keep librdkafka from printing to stderr at every reconnect attempt
void logCallback(const rd_kafka_t* /*rk*/,
                 int /*level*/,
                 const char* /*fac*/,
                 const char* /*buf*/)
{
}  // end logCallback()
#endif
//==============================================================================
/// returns the text of an XML (or HTML) reply as plain text, i.e. reverses the
///	character escapes of StringMacros::escapeString, e.g. &apos; to ' and &#010; to new line
std::string unescapeXML(const std::string& str)
{
	static const std::vector<std::pair<std::string, std::string>> entities(
	    {{"&apos;", "'"},
	     {"&quot;", "\""},
	     {"&lt;", "<"},
	     {"&gt;", ">"},
	     {"&nbsp;", " "},
	     {"&amp;", "&"}});

	std::string retStr;
	retStr.reserve(str.size());
	for(size_t i = 0; i < str.size(); ++i)
	{
		if(str[i] != '&')
		{
			retStr += str[i];
			continue;
		}

		bool found = false;
		for(const auto& entity : entities)
			if(str.compare(i, entity.first.size(), entity.first) == 0)
			{
				retStr += entity.second;
				i += entity.first.size() - 1;
				found = true;
				break;
			}
		if(found)
			continue;

		// numeric character, e.g. &#010; or &#160;
		size_t end = str.find(';', i);
		if(i + 2 < str.size() && str[i + 1] == '#' && end != std::string::npos &&
		   end > i + 2 && end - i <= 7 &&
		   str.find_first_not_of("0123456789", i + 2) == end)
		{
			const unsigned long code = std::stoul(str.substr(i + 2, end - i - 2));
			if(code == 160)
				retStr += ' ';  // non-breaking space
			else if(code == 8211 || code == 8212)
				retStr += '-';  // long dashes
			else if(code == 9 || code == 10 || (code >= 32 && code < 127))
				retStr += (char)code;
			else
				retStr += '?';
			i = end;
			continue;
		}
		retStr += str[i];  // not an escape
	}
	return retStr;
}  // end unescapeXML()

}  // namespace

//==============================================================================
OtsKafkaPublisher& OtsKafkaPublisher::getInstance(void)
{
	static OtsKafkaPublisher instance;
	return instance;
}  // end getInstance()

//==============================================================================
OtsKafkaPublisher::OtsKafkaPublisher(void)
{
	const Settings_t defaultSettings{};
	for(size_t i = 0; i < 4; ++i)
	{
		topics_[i].name                 = defaultSettings.topicNames[i];
		topics_[i].rateWindowMaxRecords = RATE_WINDOW_MAX_RECORDS;
	}
	topics_[(size_t)Topic::ACTIONS].rateWindowMaxRecords = RATE_WINDOW_MAX_ACTION_RECORDS;

	//instance fields: identify the ots instance and artdaq partition, from the ots environment
	key_ = getEnvString("OTS_SETUP_TYPE");
	{
		char hostname[256] = "";
		gethostname(hostname, sizeof(hostname) - 1);
		std::string gatewayHost = getEnvString("OTS_GATEWAY_HOST");
		baseInstanceFields_.push_back({"subsystem", key_});
		baseInstanceFields_.push_back({"owner", getEnvString("OTS_OWNER")});
		baseInstanceFields_.push_back(
		    {"gateway",
		     (gatewayHost.size() ? gatewayHost : std::string(hostname)) + ":" +
		         getEnvString("OTS_MAIN_PORT")});
		baseInstanceFields_.push_back({"host", hostname});
	}
	std::string partition = getEnvString("ARTDAQ_PARTITION_NUMBER");
	if(partition == "")
		partition = getEnvString("ARTDAQ_PARTITION");
	baseInstanceFields_.push_back({"partition", partition});
	baseInstanceFields_.push_back({"userData", getEnvString("USER_DATA")});
	instanceFields_ = baseInstanceFields_;
}  // end constructor()

//==============================================================================
/// configure
///	Applies the settings (see KafkaPublisherTable). Can be called again: the producer is
/// 	closed, and created again with the new settings on the next publish.
void OtsKafkaPublisher::configure(const Settings_t& settings)
{
	if(publisherDestroyed)
		return;

	std::lock_guard<std::mutex> lock(mutex_);

	//stop publishing while changing the settings
	for(auto& topic : topics_)
		topic.enabled = false;

#ifdef OTS_HAVE_RDKAFKA
	if(producer_)
	{
		rd_kafka_flush(producer_, 2000 /*timeout_ms*/);
		for(auto& topic : topics_)
			if(topic.handle)
			{
				rd_kafka_topic_destroy(topic.handle);
				topic.handle = nullptr;
			}
		rd_kafka_destroy(producer_);
		producer_ = nullptr;
	}
#endif
	producerCreated_ = false;

	brokers_ = settings.brokers;

	instanceFields_ = baseInstanceFields_;
	for(const auto& extraField : splitCSV(settings.extraFieldsCSV))
	{
		size_t i = extraField.find('=');
		if(i == std::string::npos || i == 0)
			continue;
		instanceFields_.push_back({extraField.substr(0, i), extraField.substr(i + 1)});
	}

	actionsExclude_ = splitCSV(settings.actionsExcludeCSV);

	for(size_t i = 0; i < 4; ++i)
	{
		if(settings.topicNames[i].size())
			topics_[i].name = settings.topicNames[i];
		topics_[i].enabled = brokers_.size() && settings.publish[i];
	}
}  // end configure()

//==============================================================================
OtsKafkaPublisher::~OtsKafkaPublisher(void)
{
	publisherDestroyed = true;
	std::lock_guard<std::mutex> lock(mutex_);  //wait for a publish in progress
#ifdef OTS_HAVE_RDKAFKA
	if(!producer_)
		return;
	rd_kafka_flush(producer_, 2000 /*timeout_ms*/);
	for(auto& topic : topics_)
		if(topic.handle)
			rd_kafka_topic_destroy(topic.handle);
	rd_kafka_destroy(producer_);
#endif
}  // end destructor()

//==============================================================================
bool OtsKafkaPublisher::isEnabled(Topic topic) const
{
	if(publisherDestroyed)
		return false;
	return topics_[(size_t)topic].enabled;
}  // end isEnabled()

//==============================================================================
const std::string& OtsKafkaPublisher::getTopicName(Topic topic) const
{ return topics_[(size_t)topic].name; }  // end getTopicName()

//==============================================================================
bool OtsKafkaPublisher::isActionExcluded(const std::string& requestType) const
{
	if(publisherDestroyed)
		return true;
	std::lock_guard<std::mutex> lock(mutex_);  //configure() can change the list
	// each entry can use the wildcard *, e.g. "get*" (see StringMacros::wildCardMatch)
	for(const auto& exclude : actionsExclude_)
		if(exclude.size() && StringMacros::wildCardMatch(exclude, requestType))
			return true;
	return false;
}  // end isActionExcluded()

//==============================================================================
/// createProducer
///	Called with mutex_ locked, on the first publish.
void OtsKafkaPublisher::createProducer(void)
{
	producerCreated_ = true;  //only attempt once

#ifdef OTS_HAVE_RDKAFKA
	char             errstr[512];
	rd_kafka_conf_t* conf = rd_kafka_conf_new();

	std::string clientId = "ots-" + key_ + "-" + std::to_string(getpid());
	std::vector<std::pair<std::string, std::string>> settings(
	    {{"bootstrap.servers", brokers_},
	     {"client.id", clientId},
	     //drop records that could not be delivered after 5 minutes, e.g. broker is down
	     {"message.timeout.ms", "300000"},
	     //limit the memory held while the broker is down
	     {"queue.buffering.max.messages", "10000"},
	     {"socket.keepalive.enable", "true"}});
	for(const auto& setting : settings)
		if(rd_kafka_conf_set(conf,
		                     setting.first.c_str(),
		                     setting.second.c_str(),
		                     errstr,
		                     sizeof(errstr)) != RD_KAFKA_CONF_OK)
		{
			__COUT_WARN__ << "Kafka publishing is disabled, illegal " << setting.first
			              << " = '" << setting.second << "': " << errstr << __E__;
			rd_kafka_conf_destroy(conf);
			return;
		}

	rd_kafka_conf_set_opaque(conf, this);
	rd_kafka_conf_set_dr_msg_cb(conf, deliveryReportCallback);
	rd_kafka_conf_set_error_cb(conf, errorCallback);
	rd_kafka_conf_set_log_cb(conf, logCallback);

	producer_ = rd_kafka_new(RD_KAFKA_PRODUCER, conf, errstr, sizeof(errstr));
	if(!producer_)
	{
		__COUT_WARN__
		    << "Kafka publishing is disabled, the producer could not be created: "
		    << errstr << __E__;
		rd_kafka_conf_destroy(conf);  //conf is only owned by producer on success
		return;
	}

	for(auto& topic : topics_)
	{
		if(!topic.enabled || topic.name == "")
			continue;
		topic.handle = rd_kafka_topic_new(producer_, topic.name.c_str(), nullptr);
		if(!topic.handle)
			__COUT_WARN__ << "Kafka publishing to topic '" << topic.name
			              << "' is disabled: " << rd_kafka_err2str(rd_kafka_last_error())
			              << __E__;
	}

	__COUT_INFO__ << "Publishing to Kafka at " << brokers_ << " with key '" << key_
	              << "': " << getStatusString() << __E__;
#else
	__COUT_WARN__ << "Kafka publishing is enabled in the KafkaPublisherTable, but it is "
	                 "disabled because librdkafka was not found at compile time."
	              << __E__;
#endif
}  // end createProducer()

//==============================================================================
/// escapeJSON
///	Returns str ready to be placed inside a JSON string, i.e. with quotes, backslashes,
/// 	and all control characters (e.g. terminal color codes) escaped.
///	Bytes that are not valid UTF-8 (e.g. a character cut in half by a truncation) are
/// 	replaced by the replacement character, so that the record is always valid JSON.
std::string OtsKafkaPublisher::escapeJSON(const std::string& str)
{
	std::string retStr;
	retStr.reserve(str.size() + 20);
	char hex[8];
	for(size_t i = 0; i < str.size(); ++i)
	{
		const unsigned char c = str[i];
		switch(c)
		{
		case '\n':
			retStr += "\\n";
			break;
		case '"':
			retStr += "\\\"";
			break;
		case '\t':
			retStr += "\\t";
			break;
		case '\r':
			retStr += "\\r";
			break;
		case '\\':
			retStr += "\\\\";
			break;
		default:
			if(c < 0x20 || c == 0x7f)
			{
				snprintf(hex, sizeof(hex), "\\u%04x", c);
				retStr += hex;
			}
			else if(c < 0x80)
				retStr += (char)c;
			else  // character of more than one byte: copy only if complete and valid UTF-8
			{
				const size_t characterSize = (c >= 0xC2 && c <= 0xDF)   ? 2
				                             : (c >= 0xE0 && c <= 0xEF) ? 3
				                             : (c >= 0xF0 && c <= 0xF4) ? 4
				                                                        : 0;
				bool         isValid = characterSize && i + characterSize <= str.size();
				for(size_t j = 1; isValid && j < characterSize; ++j)
				{
					const unsigned char nextByte = str[i + j];
					if((nextByte & 0xC0) != 0x80)
						isValid = false;
					else if(j == 1 && ((c == 0xE0 && nextByte < 0xA0) ||
					                   (c == 0xED && nextByte > 0x9F) ||
					                   (c == 0xF0 && nextByte < 0x90) ||
					                   (c == 0xF4 && nextByte > 0x8F)))
						isValid = false;  // not a valid code point
				}

				if(isValid)
				{
					retStr.append(str, i, characterSize);
					i += characterSize - 1;
				}
				else
					retStr += "\\ufffd";
			}
		}
	}
	return retStr;
}  // end escapeJSON()

//==============================================================================
/// writeJSONField
///	Writes ,"name":value to the record. The fields that are numbers (e.g. partition,
/// 	portOffset, duration_ms) are written as JSON numbers, and the fields that are flags
/// 	(e.g. asynchronous) as true or false, so that a reader does not have to convert them.
///	A number field without a valid value is written as null. All other fields are strings.
static void writeJSONField(std::stringstream& record,
                           const std::string& name,
                           const std::string& value)
{
	static const std::vector<std::string> numberFields(
	    {"partition", "portOffset", "partitionOffset", "duration_ms", "line"});
	static const std::vector<std::string> flagFields(
	    {"asynchronous", "email", "parametersTruncated"});

	record << ",\"" << OtsKafkaPublisher::escapeJSON(name) << "\":";
	if(std::find(numberFields.begin(), numberFields.end(), name) != numberFields.end())
	{
		const size_t start = value.size() && value[0] == '-' ? 1 : 0;
		if(value.size() > start && value.size() < 19 &&
		   value.find_first_not_of("0123456789", start) == std::string::npos)
			record << std::stoll(
			    value);  // not the text itself, e.g. 007 is not a JSON number
		else
			record << "null";
	}
	else if(std::find(flagFields.begin(), flagFields.end(), name) != flagFields.end())
		record << (value == "1" || value == "true" ? "true" : "false");
	else
		record << "\"" << OtsKafkaPublisher::escapeJSON(value) << "\"";
}  // end writeJSONField()

//==============================================================================
/// publish
///	Publishes one JSON record. At most RATE_WINDOW_MAX_RECORDS (RATE_WINDOW_MAX_ACTION_RECORDS
/// 	for the actions topic) are published per topic per RATE_WINDOW_S; the next published
/// 	record says how many were dropped.
///	If dedupKey is not empty, identical keys are published once per DEDUP_WINDOW_S; the
/// 	next published record says how many repeats were suppressed.
void OtsKafkaPublisher::publish(Topic              topic,
                                const std::string& type,
                                const fields_t&    fields,
                                const std::string& message,
                                const std::string& dedupKey /* = "" */,
                                const fields_t&    parameters /* = fields_t() */)
{
	if(publisherDestroyed)  //e.g. called from a destructor at process exit
		return;

	TopicInfo_t& topicInfo = topics_[(size_t)topic];
	if(!topicInfo.enabled)
		return;

	std::lock_guard<std::mutex> lock(mutex_);
	if(publisherDestroyed)  //destroyed while waiting for the lock
		return;
	if(!producerCreated_)
		createProducer();
	if(!producer_ || !topicInfo.handle)
		return;

	const time_t now = ::time(0);

	//suppress duplicates within window
	DedupEntry_t* dedup = nullptr;
	if(dedupKey.size())
	{
		//prune expired entries, if dedup map is getting large
		if(dedupMap_.size() > 1000)
			for(auto it = dedupMap_.begin(); it != dedupMap_.end();)
			{
				if(now - it->second.lastPublishedTime >= DEDUP_WINDOW_S)
					it = dedupMap_.erase(it);
				else
					++it;
			}

		dedup = &dedupMap_[std::hash<std::string>{}(topicInfo.name + "|" + dedupKey)];
		if(dedup->lastPublishedTime && now - dedup->lastPublishedTime < DEDUP_WINDOW_S)
		{
			++dedup->suppressedCount;
			++duplicateCount_;
			return;
		}
	}

	//limit the record rate
	size_t rateDropped = 0;
	if(now - topicInfo.rateWindowStart >= RATE_WINDOW_S)
	{
		rateDropped = topicInfo.rateWindowDropped;  //report drops of previous window
		topicInfo.rateWindowStart   = now;
		topicInfo.rateWindowCount   = 0;
		topicInfo.rateWindowDropped = 0;
	}
	if(topicInfo.rateWindowCount >= topicInfo.rateWindowMaxRecords)
	{
		++topicInfo.rateWindowDropped;
		++rateLimitedCount_;
		return;
	}
	++topicInfo.rateWindowCount;

	std::stringstream record;
	record << "{\"v\":" << RECORD_VERSION << ",\"time\":" << now << ",\"type\":\""
	       << escapeJSON(type) << "\"";
	for(const auto& field : instanceFields_)
		writeJSONField(record, field.first, field.second);
	for(const auto& field : fields)
		writeJSONField(record, field.first, field.second);
	if(parameters.size())
	{
		record << ",\"parameters\":{";
		bool first = true;
		for(const auto& parameter : parameters)
		{
			record << (first ? "" : ",") << "\"" << escapeJSON(parameter.first) << "\":\""
			       << escapeJSON(parameter.second) << "\"";
			first = false;
		}
		record << "}";
	}
	//repeats is in every record, it is 0 for the records that are never suppressed (no dedupKey)
	record << ",\"pid\":" << getpid()
	       << ",\"repeats\":" << (dedup ? dedup->suppressedCount : 0)
	       << ",\"dropped\":" << rateDropped << ",\"message\":\""
	       << escapeJSON(message.size() > MAX_MESSAGE_SIZE
	                         ? message.substr(0, MAX_MESSAGE_SIZE) + "..."
	                         : message)
	       << "\"}";

	if(produce(topic, record.str()) && dedup)
	{
		dedup->lastPublishedTime = now;
		dedup->suppressedCount   = 0;
	}

	poll();
}  // end publish()

//==============================================================================
/// produce
///	Called with mutex_ locked. Returns true if record was queued for delivery (non-blocking).
bool OtsKafkaPublisher::produce(Topic topic, const std::string& record)
{
#ifdef OTS_HAVE_RDKAFKA
	if(rd_kafka_produce(topics_[(size_t)topic].handle,
	                    RD_KAFKA_PARTITION_UA,
	                    RD_KAFKA_MSG_F_COPY,
	                    (void*)record.data(),
	                    record.size(),
	                    key_.data(),
	                    key_.size(),
	                    nullptr /*msg_opaque*/) == -1)
	{
		++queueFullCount_;
		lastKafkaError_ = rd_kafka_err2str(rd_kafka_last_error());
		return false;
	}
	++publishedCount_;
	return true;
#else
	(void)topic;
	(void)record;
	return false;
#endif
}  // end produce()

//==============================================================================
/// poll
///	Called with mutex_ locked. Serves the delivery reports, and occasionally prints the
/// 	status when records were lost.
void OtsKafkaPublisher::poll(void)
{
	if(!producer_)
		return;
#ifdef OTS_HAVE_RDKAFKA
	rd_kafka_poll(producer_, 0 /*timeout_ms, i.e. non-blocking*/);
#endif

	const size_t failures = deliveryFailedCount_ + queueFullCount_;
	const time_t now      = ::time(0);
	if(failures != lastStatusPrintFailures_ && now - lastStatusPrintTime_ >= 5 * 60)
	{
		lastStatusPrintFailures_ = failures;
		lastStatusPrintTime_     = now;
		__COUT_WARN__ << "Records are failing to publish to Kafka. " << getStatusString()
		              << __E__;
	}
}  // end poll()

//==============================================================================
std::string OtsKafkaPublisher::getStatusString(void) const
{
	std::stringstream ss;
	ss << "Kafka topics at '" << brokers_ << "':";
	for(const auto& topic : topics_)
		ss << " " << topic.name << (topic.enabled ? "(on)" : "(off)");
	if(!producer_)
	{
		ss << "; no producer";
		return ss.str();
	}
	ss << "; published " << publishedCount_ << ", delivered " << deliveredCount_
	   << ", delivery failed " << deliveryFailedCount_ << ", queue full "
	   << queueFullCount_ << ", duplicates suppressed " << duplicateCount_
	   << ", rate limited " << rateLimitedCount_;
	if(lastKafkaError_.size())
		ss << ", last Kafka error: " << lastKafkaError_;
	return ss.str();
}  // end getStatusString()

//==============================================================================
OtsKafkaRequestRecord::OtsKafkaRequestRecord(
    const std::string&           source,
    const std::string&           requestType,
    const std::string&           username,
    const std::string&           ip,
    bool                         automated,
    std::function<std::string()> getErrorFunction)
    : source_(source)
    , requestType_(requestType)
    , username_(username)
    , ip_(ip)
    , automated_(automated)
    , getErrorFunction_(getErrorFunction)
    , startTime_(std::chrono::steady_clock::now())
{
	OtsKafkaPublisher& publisher = OtsKafkaPublisher::getInstance();
	enabled_                     = publisher.isEnabled(OtsKafkaPublisher::Topic::ERROR) ||
	                               publisher.isEnabled(OtsKafkaPublisher::Topic::ACTIONS);
}  // end OtsKafkaRequestRecord constructor()

//==============================================================================
/// addParameters
///	Adds the parameters of a URL query string or of URL-encoded POST data ("a=1&b=2").
///	Values are URI decoded, and truncated to MAX_PARAMETER_SIZE each and
/// 	MAX_PARAMETERS_SIZE in total. RequestType (it is already a field) and RequestOrigin
/// 	are skipped, and the values of session and password parameters are not recorded.
void OtsKafkaRequestRecord::addParameters(const std::string& urlEncodedData)
{
	if(!enabled_)
		return;

	if(urlEncodedData.compare(0, 2, "--") ==
	   0)  // multipart POST data, e.g. a file upload
	{
		parameters_.push_back({"multipartData", "(not recorded)"});
		return;
	}

	size_t pos = 0;
	while(pos < urlEncodedData.size())
	{
		if(parametersSize_ >= OtsKafkaPublisher::MAX_PARAMETERS_SIZE)
		{
			parametersTruncated_ = true;
			return;
		}

		size_t end = urlEncodedData.find('&', pos);
		if(end == std::string::npos)
			end = urlEncodedData.size();
		size_t equals = urlEncodedData.find('=', pos);
		if(equals == std::string::npos || equals > end)
			equals = end;  // name without value

		std::string name = urlEncodedData.substr(pos, equals - pos);
		//only take the start of the value, before decoding (e.g. for a large table upload)
		std::string value;
		if(equals < end)
			value = urlEncodedData.substr(
			    equals + 1,
			    std::min(end - equals - 1, 3 * OtsKafkaPublisher::MAX_PARAMETER_SIZE));
		const bool valueCut = equals < end && value.size() < end - equals - 1;
		pos                 = end + 1;

		//RequestOrigin is set by the page code for every request, not chosen by the user
		if(name == "" || name == "RequestType" || name == "RequestOrigin")
			continue;

		std::string lowerName = name;
		std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);
		if(lowerName.find("cookie") != std::string::npos ||
		   lowerName.find("passw") != std::string::npos ||
		   lowerName.find("secret") != std::string::npos ||
		   lowerName.find("token") != std::string::npos ||
		   (lowerName.size() >= 2 &&
		    lowerName.compare(lowerName.size() - 2, 2, "pw") == 0))  // e.g. newPw
		{
			const std::string notRecordedValue = "(not recorded)";
			parametersSize_ += name.size() + notRecordedValue.size();
			parameters_.push_back({name, notRecordedValue});
			continue;
		}

		//remove an incomplete % escape at the end (e.g. from the cut above), the decoding expects two characters after each %
		for(size_t i = value.size() > 2 ? value.size() - 2 : 0; i < value.size(); ++i)
			if(value[i] == '%')
			{
				value.resize(i);
				break;
			}

		try
		{
			value = StringMacros::decodeURIComponent(value);
		}
		catch(...)
		{
		}  // keep the value as it was sent
		if(valueCut || value.size() > OtsKafkaPublisher::MAX_PARAMETER_SIZE)
		{
			if(value.size() > OtsKafkaPublisher::MAX_PARAMETER_SIZE)
				value.resize(OtsKafkaPublisher::MAX_PARAMETER_SIZE);
			value += "...";
			parametersTruncated_ = true;
		}
		parametersSize_ += name.size() + value.size();
		parameters_.push_back({name, value});
	}
}  // end addParameters()

//==============================================================================
/// destructor publishes, so must never throw
OtsKafkaRequestRecord::~OtsKafkaRequestRecord(void)
{
	if(!enabled_)
		return;

	try
	{
		OtsKafkaPublisher& publisher = OtsKafkaPublisher::getInstance();

		if(error_ == "" && getErrorFunction_)
			error_ = getErrorFunction_();
		// the error comes from the reply of the request, where some characters are escaped (e.g. &apos;)
		error_ = unescapeXML(error_);

		OtsKafkaPublisher::fields_t fields({{"source", source_},
		                                    {"requestType", requestType_},
		                                    {"user", username_},
		                                    {"ip", ip_}});
		fields.insert(fields.end(), fields_.begin(), fields_.end());
		if(parametersTruncated_)
			fields.push_back({"parametersTruncated", "true"});

		if(error_.size())
			publisher.publish(OtsKafkaPublisher::Topic::ERROR,
			                  "requestError",
			                  fields,
			                  error_,
			                  source_ + "|" + requestType_ + "|" + error_ /*dedupKey*/,
			                  parameters_);

		// Only user actions are published, not the polling or display requests of a page:
		//	- not the automated requests of the supervisor (property AutomatedRequestTypes)
		//	- not the request types excluded by the KafkaPublisherTable (ActionsExcludeRequestTypes)
		//	- not the poll for the completion of an action already published, i.e. a request
		//		with parameter NotDoneID (e.g. runFEMacro, while a long macro is running)
		bool isCompletionPoll = false;
		for(const auto& parameter : parameters_)
			if(parameter.first == "NotDoneID" && parameter.second != "" &&
			   parameter.second != "0")
				isCompletionPoll = true;

		if(!automated_ && !isCompletionPoll && !publisher.isActionExcluded(requestType_))
		{
			fields.push_back({"result", error_.size() ? "error" : "ok"});
			fields.push_back(
			    {"duration_ms",
			     std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
			                        std::chrono::steady_clock::now() - startTime_)
			                        .count())});
			// The message is the request with its parameters, as one readable line, e.g.
			//	"runFEMacro: feUIDSelected=DTC0R, macroName=Test ROC Links, inputArgs=..."
			//	(the full parameters are in the nested "parameters" of the record)
			std::string message = requestType_;
			{
				const size_t maxValueSize = 150, maxMessageSize = 500;
				bool         first = true;
				for(const auto& parameter : parameters_)
				{
					if(parameter.first == "CookieCode" ||
					   parameter.first == "RequestOrigin" || parameter.second == "")
						continue;
					message += (first ? ": " : ", ") + parameter.first + "=" +
					           (parameter.second.size() > maxValueSize
					                ? parameter.second.substr(0, maxValueSize) + "..."
					                : parameter.second);
					first = false;
					if(message.size() > maxMessageSize)
					{
						message = message.substr(0, maxMessageSize) + "...";
						break;
					}
				}
			}
			publisher.publish(OtsKafkaPublisher::Topic::ACTIONS,
			                  "request",
			                  fields,
			                  error_.size() ? error_ : message,
			                  "" /*dedupKey*/,
			                  parameters_);
		}
	}
	catch(...)
	{
	}  // ignore all errors, never throw from destructor
}  // end OtsKafkaRequestRecord destructor()

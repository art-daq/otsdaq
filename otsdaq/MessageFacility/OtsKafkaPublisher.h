#ifndef _ots_OtsKafkaPublisher_h_
#define _ots_OtsKafkaPublisher_h_

#include <chrono>
#include <ctime>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// forward declarations of librdkafka handles (so that rdkafka.h is only needed in the .cc)
struct rd_kafka_s;
struct rd_kafka_topic_s;

namespace ots
{

// clang-format off

////// class define
/// OtsKafkaPublisher
///	Publishes what an ots user sees to Kafka, one JSON record per event, so that there
/// 	is one persistent record shared by all ots instances:
///		OtsError			:= requests that come back with an error (the red box)
///		OtsSystemMessages	:= system messages (WebUsers::addSystemMessage)
///		OtsActions			:= user requests (buttons), state machine commands, and system logbook entries
///		OtsConsole			:= Console messages, published by the MessageFacility Kafka
///								destination (see MessageFacilityTable), not by this class
///
///	Every record has the same instance fields (see getInstanceFields()), so that the
/// 	records of all ots areas (port offsets) and artdaq partitions can share the topics.
///
///	Publishing is enabled by environment variables:
///		OTS_KAFKA_BROKERS		:= Kafka bootstrap servers, e.g. "kafkahost:9092" (publishing is disabled if not set)
///		OTS_KAFKA_PUBLISH		:= CSV of what to publish: error, system, actions, console; or all (disabled if not set)
///		OTS_KAFKA_TOPIC_ERROR, OTS_KAFKA_TOPIC_SYSTEM, OTS_KAFKA_TOPIC_ACTIONS, OTS_KAFKA_TOPIC_CONSOLE
///								:= topic names (optional, default OtsError, OtsSystemMessages, OtsActions, OtsConsole)
///		OTS_KAFKA_EXTRA_FIELDS	:= CSV of name=value added to the instance fields (optional),
///								e.g. "area=ots_ops,portOffset=0,partitionOffset=0"
///		OTS_KAFKA_ACTIONS_EXCLUDE := CSV of request types not to publish as actions (optional)
///
///	Note: publish is non-blocking. If the broker is unreachable, records are queued
/// 	(and eventually dropped) by librdkafka, and never hold up a request.
///	Note: after the instance is destroyed at process exit, publish does nothing, so it is
/// 	safe to call from destructors (e.g. the Gateway's "ots shutdown." logbook entry).
class OtsKafkaPublisher
{
  public:
	enum class Topic
	{
		ERROR,
		SYSTEM,
		ACTIONS,
		CONSOLE,
	};
	typedef std::vector<std::pair<std::string /*name*/, std::string /*value*/>> fields_t;

	static OtsKafkaPublisher&	getInstance							(void);

	bool 						isEnabled							(Topic topic) const;
	const std::string&			getBrokers							(void) const { return brokers_; }
	const std::string&			getTopicName						(Topic topic) const;
	const fields_t&				getInstanceFields					(void) const { return instanceFields_; }
	bool 						isActionExcluded					(const std::string& requestType) const;

	///publish one record: version, time, type, then instance fields, then fields, then parameters, then message
	///	dedupKey: if not empty, identical keys are only published once per DEDUP_WINDOW_S
	///	parameters: if not empty, written as the nested JSON object "parameters", e.g. the parameters of a web request
	void 						publish								(Topic topic, const std::string& type,
																	 const fields_t& fields, const std::string& message,
																	 const std::string& dedupKey = "",
																	 const fields_t& parameters = fields_t());
	std::string 				getStatusString						(void) const;

	static std::string			escapeJSON							(const std::string& str);

	static const int 			RECORD_VERSION; ///< "v" in every record, to be incremented when the meaning of a field changes or a field is removed
	static const time_t 		DEDUP_WINDOW_S;
	static const time_t 		RATE_WINDOW_S;
	static const size_t 		RATE_WINDOW_MAX_RECORDS; ///< per topic, except the actions topic
	static const size_t 		RATE_WINDOW_MAX_ACTION_RECORDS; ///< high, because the actions topic is an audit stream
	static const size_t 		MAX_MESSAGE_SIZE;
	static const size_t 		MAX_PARAMETER_SIZE; ///< of one request parameter value
	static const size_t 		MAX_PARAMETERS_SIZE; ///< of all request parameter values of one record

	///counters are public for the librdkafka callbacks
	size_t						publishedCount_ = 0, deliveredCount_ = 0, deliveryFailedCount_ = 0;
	size_t						duplicateCount_ = 0, rateLimitedCount_ = 0, queueFullCount_ = 0;
	std::string					lastKafkaError_;

  private:
								OtsKafkaPublisher					(void);
								~OtsKafkaPublisher					(void);
								OtsKafkaPublisher					(const OtsKafkaPublisher&) = delete;
	OtsKafkaPublisher&			operator=							(const OtsKafkaPublisher&) = delete;

	void 						createProducer						(void); ///< on first publish, so that processes that never publish have no producer
	bool 						produce								(Topic topic, const std::string& record);
	void 						poll								(void);

	struct TopicInfo_t
	{
		std::string				name;
		bool					enabled 		= false;
		rd_kafka_topic_s*		handle 			= nullptr;
		time_t					rateWindowStart = 0;
		size_t					rateWindowCount = 0, rateWindowDropped = 0;
		size_t					rateWindowMaxRecords = 0;
	}; //end TopicInfo_t struct

	struct DedupEntry_t
	{
		time_t 					lastPublishedTime = 0;
		size_t 					suppressedCount   = 0;
	}; //end DedupEntry_t struct

	mutable std::mutex			mutex_;
	std::string 				brokers_, key_ /*subsystem*/;
	fields_t					instanceFields_;
	std::vector<std::string>	actionsExclude_;
	TopicInfo_t					topics_[4];
	bool 						producerCreated_ = false;
	rd_kafka_s*					producer_ 		= nullptr;

	std::unordered_map<size_t /*dedupKey hash*/, DedupEntry_t>
								dedupMap_;
	time_t						lastStatusPrintTime_ = 0;
	size_t						lastStatusPrintFailures_ = 0;
};

////// class define
/// OtsKafkaRequestRecord
///	Declared at the start of a web request handler, after the user access check. When the
///	handler returns (by any path), the destructor publishes:
///		- an OtsActions record, if the request was not automated (i.e. a user action)
///		- an OtsError record, if the reply has an error (getErrorFunction or setError)
///	Both have the request parameters (see addParameters), so that the records say what
///	was requested, not only which request type.
class OtsKafkaRequestRecord
{
  public:
								OtsKafkaRequestRecord				(const std::string& source, const std::string& requestType,
																	 const std::string& username, const std::string& ip,
																	 bool automated, std::function<std::string()> getErrorFunction);
								~OtsKafkaRequestRecord				(void);

	void 						setError							(const std::string& error) { error_ = error; }
	void 						addField							(const std::string& name, const std::string& value) { fields_.push_back({name, value}); }
	///add the parameters of a URL query string or of URL-encoded POST data ("a=1&b=2")
	///	Values are URI decoded and truncated. Session and password parameters are not recorded.
	void 						addParameters						(const std::string& urlEncodedData);

  private:
	bool 						enabled_;
	std::string 				source_, requestType_, username_, ip_, error_;
	bool 						automated_;
	std::function<std::string()>getErrorFunction_;
	OtsKafkaPublisher::fields_t fields_, parameters_;
	size_t						parametersSize_ = 0;
	bool						parametersTruncated_ = false;
	std::chrono::steady_clock::time_point
								startTime_;
};

// clang-format on
}  // namespace ots

#endif

#include "otsdaq/ConfigurationInterface/ConfigurationManager.h"
#include "otsdaq/Macros/TablePluginMacros.h"
#include "otsdaq/MessageFacility/OtsKafkaPublisher.h"
#include "otsdaq/TablePlugins/MessageFacilityTable.h"

#include <stdio.h>
#include <algorithm>  // std::find
#include <cctype>     // isalnum
#include <fstream>    // std::fstream
#include <iostream>
using namespace ots;

// clang-format off
#define MF_CFG_FILE 						std::string(__ENV__("USER_DATA")) + "/MessageFacilityConfigurations/MessageFacilityGen.fcl"
#define MF_ARTDAQ_INTERFACE_CFG_FILE 		std::string(__ENV__("USER_DATA")) + "/MessageFacilityConfigurations/ARTDAQInterfaceMessageFacilityGen.fcl"
#define QT_CFG_FILE 						std::string(__ENV__("USER_DATA")) + "/MessageFacilityConfigurations/QTMessageViewerGen.fcl"
#define QUIET_CFG_FILE 						std::string(__ENV__("USER_DATA")) + "/MessageFacilityConfigurations/QuietForwarderGen.cfg"
#define USE_WEB_BOOL_FILE                 	std::string(__ENV__("USER_DATA")) + "/MessageFacilityConfigurations/UseWebConsole.bool"
#define USE_QT_BOOL_FILE                  	std::string(__ENV__("USER_DATA")) + "/MessageFacilityConfigurations/UseQTViewer.bool"

/// MessageFacilityTable Column names
#define COL_NAME 							"UID"
#define COL_STATUS 							TableViewColumnInfo::COL_NAME_STATUS
#define COL_ENABLE_FWD 						"EnableUDPForwarding"

#define COL_USE_WEB 						"ForwardToWebConsoleGUI"
#define COL_WEB_IP 							"WebConsoleForwardingIPAddress"
#define COL_WEB_PORT0 						"WebConsoleForwardingPort0"
#define COL_WEB_PORT1 						"WebConsoleForwardingPort1"

#define COL_USE_QT 							"ForwardToQTViewerGUI"
#define COL_QT_IP 							"QTViewerForwardingIPAddress"
#define COL_QT_PORT 						"QTViewerForwardingPort"

#define COL_EPICS_SEND 						"SendMessagesToEPICS"
#define COL_EPICS_THRESHOLD 				"SeverityThresholdToEPICS"
#define COL_EPICS_PV 						"EPICSSignalPV"
#define COL_EPICS_INTERVAL 					"EPICSSignalIntervalSeconds"

// clang-format on

MessageFacilityTable::MessageFacilityTable(void) : TableBase("MessageFacilityTable")
{
	//////////////////////////////////////////////////////////////////////
	// WARNING: the names used in C++ MUST match the Table INFO  //
	//////////////////////////////////////////////////////////////////////
}

MessageFacilityTable::~MessageFacilityTable(void) {}

void MessageFacilityTable::init(ConfigurationManager* configManager)
{
	// use isFirstAppInContext to only run once per context, for example to avoid
	//	generating files on local disk multiple times.
	bool isFirstAppInContext = configManager->isOwnerFirstAppInContext();

	//__COUTV__(isFirstAppInContext);
	if(!isFirstAppInContext)
		return;

	//	__COUTT__ << "*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*&*" << std::endl;
	//	__COUTT__ << configManager->__SELF_NODE__ << std::endl;

	bool        enableFwd = true, useWeb = true,
	            useQT = false;  // default to enabling web console
	int         fwdPort, destFwdPort;
	std::string fwdIP;
	std::string parseFilename = "/src";

	// send the messages to the alarm system with EPICS PVs (destination OtsEpicsAlarm of otsdaq-epics)
	bool        sendToEpics    = false;
	std::string epicsThreshold = "ERROR", epicsPV = "Mu2e:ots:errors";
	double      epicsInterval = 10;

	// attempt to setup forward IP:Port:FwdPort defaults
	try
	{
		fwdPort = atoi(__ENV__("OTS_MAIN_PORT")) + 30000;
	}
	catch(...)
	{
	}  // ignore errors (assume user will setup in table)
	try
	{
		destFwdPort = atoi(__ENV__("OTS_MAIN_PORT")) + 30001;
	}
	catch(...)
	{
	}  // ignore errors (assume user will setup in table)
	try
	{
		fwdIP = __ENV__("HOSTNAME");
	}
	catch(...)
	{
	}  // ignore errors (assume user will setup in table)
	try
	{
		parseFilename =
		    std::string("/") + __ENV__("OTS_ENV") + "/";  //parse on spack environment
		//override with env variable if present
		parseFilename = __ENV__("OTS_FILE_PARSE_PATTERN");  //parse on spack environment
	}
	catch(...)
	{
	}  // ignore errors (assume user will setup in table)

	__COUTTV__(parseFilename);
	try
	{
		__COUTTV__(__ENV__("TRACE_TIME_FMT"));
	}
	catch(...)
	{
	}  //ignore error

	auto childrenMap = configManager->__SELF_NODE__.getChildren();

	std::stringstream fclSs;

	// loop through all children just to be same as other tables
	//	exit loop after first active one
	for(auto& child : childrenMap)
	{
		bool status;
		child.second.getNode(COL_STATUS).getValue(status);

		if(!status)
			continue;  // skip inactive rows

		child.second.getNode(COL_ENABLE_FWD).getValue(enableFwd);

		child.second.getNode(COL_USE_WEB).getValue(useWeb);
		child.second.getNode(COL_USE_QT).getValue(useQT);

		if(!child.second.getNode(COL_WEB_PORT0).isDefaultValue())
			child.second.getNode(COL_WEB_PORT0).getValue(fwdPort);

		if(!child.second.getNode(COL_WEB_IP).isDefaultValue())
			child.second.getNode(COL_WEB_IP).getValue(fwdIP);

		if(!child.second.getNode(COL_WEB_PORT1).isDefaultValue())
			child.second.getNode(COL_WEB_PORT1).getValue(destFwdPort);

		// the EPICS columns are optional: a table info file from before they were
		//	added does not have them, then EPICS is not used
		const std::vector<std::string> columns = child.second.getChildrenNames();
		if(std::find(columns.begin(), columns.end(), COL_EPICS_SEND) == columns.end())
		{
			__COUT_WARN__ << "The " << COL_EPICS_SEND
			              << " column is missing from the Message Facility table "
			                 "(old table info file?), so messages are not sent to EPICS."
			              << __E__;
			sendToEpics = false;
		}
		else
			child.second.getNode(COL_EPICS_SEND).getValue(sendToEpics);
		if(sendToEpics && !child.second.getNode(COL_EPICS_THRESHOLD).isDefaultValue())
		{
			// the choices of the table, as MessageFacility thresholds
			const std::string choice =
			    child.second.getNode(COL_EPICS_THRESHOLD).getValue<std::string>();
			if(choice == "Error only")
				epicsThreshold = "ERROR";
			else if(choice == "Error and Warnings")
				epicsThreshold = "WARNING";
			else if(choice == "Error Warn and Info")
				epicsThreshold = "INFO";
			else
			{
				__SS__ << "Illegal Message Facility table: illegal "
				       << COL_EPICS_THRESHOLD << " '" << choice << "'." << __E__;
				__SS_THROW__;
			}
		}
		if(sendToEpics && !child.second.getNode(COL_EPICS_PV).isDefaultValue())
			child.second.getNode(COL_EPICS_PV).getValue(epicsPV);
		if(sendToEpics && !child.second.getNode(COL_EPICS_INTERVAL).isDefaultValue())
			child.second.getNode(COL_EPICS_INTERVAL).getValue(epicsInterval);

		if(useQT)
		{
			if(!child.second.getNode(COL_QT_IP).isDefaultValue())
				child.second.getNode(COL_QT_IP).getValue(fwdIP);

			if(!child.second.getNode(COL_QT_PORT).isDefaultValue())
				child.second.getNode(COL_QT_PORT).getValue(fwdPort);
		}

		__COUTT__ << "Found FWD/WEB/QT " << (COL_ENABLE_FWD ? "true" : "false") << "/"
		          << (COL_USE_WEB ? "true" : "false") << "/"
		          << (COL_USE_QT ? "true" : "false") << " and IP:Port:FwdPort " << fwdIP
		          << ":" << fwdPort << ":" << destFwdPort << " in MesageFacility table."
		          << __E__;
		break;  // take first enable row only!
	}  // end record loop

	if(useWeb && useQT)
	{
		__SS__ << "Illegal Message Facility table: "
		       << "Can only enable Web Console or QT Viewer, not both." << std::endl;
		__SS_THROW__;
	}

	std::fstream bfs;
	// output use web bool for ots script
	bfs.open(USE_WEB_BOOL_FILE, std::fstream::out | std::fstream::trunc);
	if(bfs.fail())
	{
		__SS__ << "Failed to open boolean Use of Web Console table file: "
		       << USE_WEB_BOOL_FILE << std::endl;
		__SS_THROW__;
	}
	bfs << (useWeb ? 1 : 0);
	bfs.close();

	// output use web bool for ots script
	bfs.open(USE_QT_BOOL_FILE, std::fstream::out | std::fstream::trunc);
	if(bfs.fail())
	{
		__SS__ << "Failed to open boolean Use of QT Viewer table file: "
		       << USE_QT_BOOL_FILE << std::endl;
		__SS_THROW__;
	}
	bfs << (useQT ? 1 : 0);
	bfs.close();

	if(enableFwd)  // write udp forward config
	{
		// handle using web gui
		if(useWeb)
		{
			__COUTT__ << "Forwarding to Web GUI at IP:Port:FwdPort " << fwdIP << ":"
			          << fwdPort << ":" << destFwdPort
			          << " with UDP forward MesageFacility." << __E__;

			fclSs << "otsConsole: {\n";
			fclSs << "\t"
			      << "type: UDP\n";
			fclSs << "\t"
			      << "threshold: DEBUG\n";
			fclSs << "\t"
			      << "filename_delimit: \"" << parseFilename << "\"\n";
			fclSs << "\t"
			      << "port: " << fwdPort << "\n";
			fclSs << "\t"
			      << "host: \"" << fwdIP << "\"\n";
			fclSs << "}\n";

			fclSs << "console: {\n";
			fclSs << "\t"
			      << "type: \"OTS\"\n";
			fclSs << "\t"
			      << "threshold: \"DEBUG\"\n";
			fclSs << "\t"
			      << "filename_delimit: \"" << parseFilename << "\"\n";
			fclSs << "\t"
			      << "format_string: \"|%T:%L:%N: %f:%u |\t%m\"\n";

			fclSs << "\n}\n";

			// output quiet forwarder config file
			std::stringstream qtSs;
			qtSs << "RECEIVE_PORT \t " << fwdPort << "\n";
			qtSs << "DESTINATION_PORT \t " << destFwdPort << "\n";
			qtSs << "DESTINATION_IP \t " << fwdIP << "\n";

			std::fstream qtfs;
			qtfs.open(QUIET_CFG_FILE, std::fstream::out | std::fstream::trunc);
			if(qtfs.fail())
			{
				__SS__ << "Failed to open Web Console's 'Quiet Forwarder' "
				          "table file: "
				       << QUIET_CFG_FILE << std::endl;
				__SS_THROW__;
			}
			qtfs << qtSs.str();
			qtfs.close();
			__COUTT__ << "Wrote " << QUIET_CFG_FILE << ":" << __E__ << qtSs.str()
			          << __E__;
		}

		// handle using qt viewer
		if(useQT)
		{
			__COUTT__ << "Forwarding to QT GUI  at IP:Port " << fwdIP << ":" << fwdPort
			          << " with UDP forward MesageFacility." << __E__;

			fclSs << "otsViewer: {\n";
			fclSs << "\t"
			      << "type: UDP\n";
			fclSs << "\t"
			      << "threshold: DEBUG\n";
			fclSs << "\t"
			      << "filename_delimit: \"" << parseFilename << "\"\n";
			fclSs << "\t"
			      << "port: " << fwdPort << "\n";
			fclSs << "\t"
			      << "host: \"" << fwdIP << "\"\n";
			fclSs << "}\n";

			// output QT Viewer config file
			std::fstream qtfs;
			qtfs.open(QT_CFG_FILE, std::fstream::out | std::fstream::trunc);
			if(qtfs.fail())
			{
				__SS__ << "Failed to open QT Message Viewer table file: " << QT_CFG_FILE
				       << std::endl;
				__SS_THROW__;
			}
			qtfs << "receivers: \n{\n";
			qtfs << "\t"
			     << "syslog: \n{\n";
			qtfs << "\t\t"
			     << "receiverType: "
			     << "\"UDP\""
			     << "\n";
			qtfs << "\t\t"
			     << "port: " << fwdPort << "\n";
			qtfs << "\t}\n";  // close syslog
			qtfs << "}\n";    // close receivers
			qtfs << "\n";
			qtfs << "threshold: "
			     << "DEBUG"
			     << "\n";
			qtfs.close();
		}
	}
	else  // write cout config (not forwarding to external process)
	{
		__COUTT__ << "Using cout-only MesageFacility table." << std::endl;
		fclSs << "console: {\n";
		fclSs << "\t"
		      << "type: \"OTS\"\n";
		fclSs << "\t"
		      << "threshold: \"DEBUG\"\n";
		fclSs << "\t"
		      << "filename_delimit: \"" << parseFilename << "\"\n";
		fclSs << "\t"
		      << "format_string: \"|%T:%L:%N: %f:%u |\t%m\"\n";

		fclSs << "\n}\n";
	}

	// Kafka publishing (see otsdaq/MessageFacility/OtsKafkaPublisher.h), opt-in by an
	//	enabled record in the Context table KafkaPublisherTable. That table is a Context
	//	member only if it is listed in the additional optional tables file
	//	ConfigurationManager::CONTEXT_ADDITIONAL_OPTIONAL_TABLES_FILENAME:
	//	- configure the publisher of this process (errors, system messages, actions)
	//	- add a Kafka destination for the Console messages, in ots and artdaq processes
	{
		OtsKafkaPublisher::Settings_t kafkaSettings;  // default is nothing published
		std::string                   kafkaConsoleThreshold = "WARNING";

		const std::string kafkaTableName = "KafkaPublisherTable";
		auto              activeVersions = configManager->getActiveVersions();
		if(activeVersions.find(kafkaTableName) != activeVersions.end())
		{
			try
			{
				std::string usedRecord, ignoredRecords;
				for(auto& kafkaRecord :
				    configManager->getNode(kafkaTableName).getChildren())
				{
					bool kafkaStatus;
					kafkaRecord.second.getNode(COL_STATUS).getValue(kafkaStatus);
					if(!kafkaStatus)
						continue;  // skip inactive rows

					if(usedRecord.size())  // only the first enabled row is used!
					{
						ignoredRecords += (ignoredRecords.size() ? ", '" : "'") +
						                  kafkaRecord.first + "'";
						continue;
					}
					usedRecord = kafkaRecord.first;

					// Note: getValue converts environment variables, e.g. ${OTS_KAFKA_BROKERS}
					kafkaRecord.second.getNode("Brokers").getValue(kafkaSettings.brokers);
					kafkaRecord.second.getNode("PublishErrors")
					    .getValue(kafkaSettings
					                  .publish[(size_t)OtsKafkaPublisher::Topic::ERROR]);
					kafkaRecord.second.getNode("PublishSystemMessages")
					    .getValue(kafkaSettings
					                  .publish[(size_t)OtsKafkaPublisher::Topic::SYSTEM]);
					kafkaRecord.second.getNode("PublishActions")
					    .getValue(
					        kafkaSettings
					            .publish[(size_t)OtsKafkaPublisher::Topic::ACTIONS]);
					kafkaRecord.second.getNode("PublishConsole")
					    .getValue(
					        kafkaSettings
					            .publish[(size_t)OtsKafkaPublisher::Topic::CONSOLE]);
					kafkaRecord.second.getNode("ErrorTopic")
					    .getValue(
					        kafkaSettings
					            .topicNames[(size_t)OtsKafkaPublisher::Topic::ERROR]);
					kafkaRecord.second.getNode("SystemMessagesTopic")
					    .getValue(
					        kafkaSettings
					            .topicNames[(size_t)OtsKafkaPublisher::Topic::SYSTEM]);
					kafkaRecord.second.getNode("ActionsTopic")
					    .getValue(
					        kafkaSettings
					            .topicNames[(size_t)OtsKafkaPublisher::Topic::ACTIONS]);
					kafkaRecord.second.getNode("ConsoleTopic")
					    .getValue(
					        kafkaSettings
					            .topicNames[(size_t)OtsKafkaPublisher::Topic::CONSOLE]);
					kafkaRecord.second.getNode("ConsoleThreshold")
					    .getValue(kafkaConsoleThreshold);
					// The extra fields only add labels to the records, so an error here (e.g. an
					//	environment variable that is not defined) does not turn off the publishing
					try
					{
						if(!kafkaRecord.second.getNode("ExtraRecordFields")
						        .isDefaultValue())
							kafkaRecord.second.getNode("ExtraRecordFields")
							    .getValue(kafkaSettings.extraFieldsCSV);
					}
					catch(const std::runtime_error& e)
					{
						kafkaSettings.extraFieldsCSV = "";
						__COUT_WARN__
						    << "Kafka records are published without the "
						       "ExtraRecordFields of "
						    << kafkaTableName << " record '" << kafkaRecord.first
						    << "', because of an error reading them: " << e.what()
						    << __E__;
					}
					if(!kafkaRecord.second.getNode("ActionsExcludeRequestTypes")
					        .isDefaultValue())
						kafkaRecord.second.getNode("ActionsExcludeRequestTypes")
						    .getValue(kafkaSettings.actionsExcludeCSV);
				}  // end record loop

				if(ignoredRecords.size())
					__COUT_WARN__
					    << "The " << kafkaTableName
					    << " has more than one enabled record, and only the first is "
					       "used. "
					       "Used record: '"
					    << usedRecord << "'. Ignored record(s): " << ignoredRecords
					    << ". To remove this warning, disable the ignored record(s)."
					    << __E__;
			}
			catch(const std::runtime_error& e)
			{
				// never stop ots because of the Kafka settings
				kafkaSettings = OtsKafkaPublisher::Settings_t();
				__COUT_WARN__ << "Kafka publishing is disabled, because of an error "
				                 "reading the "
				              << kafkaTableName << ": " << e.what() << __E__;
			}
		}

		OtsKafkaPublisher& kafka = OtsKafkaPublisher::getInstance();
		kafka.configure(kafkaSettings);

		if(kafka.isEnabled(OtsKafkaPublisher::Topic::CONSOLE))
		{
			auto fclString = [](const std::string& str) {
				std::string retStr = "\"";
				for(const char c : str)
				{
					if(c == '"' || c == '\\')
						retStr += '\\';
					retStr += c;
				}
				return retStr + "\"";
			};
			std::string key;
			for(const auto& field : kafka.getInstanceFields())
				if(field.first == "subsystem")
					key = field.second;

			fclSs << "otsKafka: {\n";
			fclSs << "\t"
			      << "type: \"Kafka\"\n";
			fclSs << "\t"
			      << "threshold: " << fclString(kafkaConsoleThreshold) << "\n";
			fclSs << "\t"
			      << "kafka_server: " << fclString(kafka.getBrokers()) << "\n";
			fclSs << "\t"
			      << "kafka_topic: "
			      << fclString(kafka.getTopicName(OtsKafkaPublisher::Topic::CONSOLE))
			      << "\n";
			fclSs << "\t"
			      << "kafka_key: " << fclString(key) << "\n";
			fclSs << "\t"
			      << "kafka_format: \"json\"\n";
			fclSs << "\t"
			      << "kafka_max_records_per_10s: "
			      << OtsKafkaPublisher::RATE_WINDOW_MAX_RECORDS << "\n";
			// the example messages that the Console prints at startup are not for Kafka
			//	(see ConsoleSupervisor::messageFacilityReceiverWorkLoop)
			fclSs << "\t"
			      << "kafka_exclude_categories: [\"ConsoleExample\"]\n";
			fclSs << "\t"
			      << "kafka_fields: [";
			bool first = true;
			for(const auto& field : kafka.getInstanceFields())
			{
				if(field.first == "partition" || field.first == "host")
					continue;  // the plugin adds these, per process
				fclSs << (first ? "" : ", ")
				      << fclString(field.first + "=" + field.second);
				first = false;
			}
			fclSs << "]\n";
			fclSs << "}\n";
			__COUT_INFO__ << "Console messages (threshold " << kafkaConsoleThreshold
			              << ") will be published to Kafka topic '"
			              << kafka.getTopicName(OtsKafkaPublisher::Topic::CONSOLE)
			              << "' at " << kafka.getBrokers() << __E__;
		}
	}

	if(sendToEpics)  // write the destination that signals the messages with EPICS PVs
	{
		// the PV name goes into the fcl text, so accept only the characters of PV names
		for(const char c : epicsPV)
			if(!(isalnum(c) || c == ':' || c == '_' || c == '-' || c == '.'))
			{
				__SS__ << "Illegal Message Facility table: illegal character '" << c
				       << "' in the EPICS PV name '" << epicsPV << "'." << __E__;
				__SS_THROW__;
			}
		if(!(epicsInterval > 0))
			epicsInterval = 10;

		__COUTT__ << "Signaling the messages from " << epicsThreshold
		          << " to the EPICS PV " << epicsPV << " every " << epicsInterval
		          << " s at most." << __E__;

		fclSs << "otsEpicsAlarm: {\n";
		fclSs << "\t"
		      << "type: OtsEpicsAlarm\n";
		fclSs << "\t"
		      << "threshold: " << epicsThreshold << "\n";
		fclSs << "\t"
		      << "pv: \"" << epicsPV << "\"\n";
		fclSs << "\t"
		      << "interval_s: " << epicsInterval << "\n";
		fclSs << "}\n";
	}

	// generate MF_CFG_FILE file
	std::fstream fs;
	fs.open(MF_CFG_FILE, std::fstream::out | std::fstream::trunc);
	if(fs.fail())
	{
		__SS__ << "Failed to open Message Facility table file: " << MF_CFG_FILE << __E__;
		__SS_THROW__;
	}
	else
		__COUTT__ << "Opened.. " << MF_CFG_FILE << __E__;

	// generate MF_CFG_MF_ARTDAQ_INTERFACE_CFG_FILE file
	std::fstream artdaqfs;
	artdaqfs.open(MF_ARTDAQ_INTERFACE_CFG_FILE, std::fstream::out | std::fstream::trunc);
	if(artdaqfs.fail())
	{
		__SS__ << "Failed to open artdaq interface Message Facility table file: "
		       << MF_ARTDAQ_INTERFACE_CFG_FILE << __E__;
		__SS_THROW__;
	}
	else
		__COUTT__ << "Opened for artdaq.. " << MF_ARTDAQ_INTERFACE_CFG_FILE << __E__;

	// close MF config files
	artdaqfs << fclSs.str();
	// fs << fclSs.str() << "\nfile: {type:\"file\" filename:\"/dev/null\"}\n";
	fs << fclSs.str() << "\nfile: \"\"\n";
	fs.close();
	artdaqfs.close();

	__COUTT__ << "Wrote " << __E__ << fclSs.str() << __E__;

}  // end init()

DEFINE_OTS_TABLE(MessageFacilityTable)

#ifndef _ots_CoreSupervisorBase_h_
#define _ots_CoreSupervisorBase_h_

#include "otsdaq/FiniteStateMachine/RunControlStateMachine.h"
#include "otsdaq/SOAPUtilities/SOAPMessenger.h"
#include "otsdaq/WorkLoopManager/WorkLoopManager.h"

#include "otsdaq/CoreSupervisors/CorePropertySupervisorBase.h"

#include "otsdaq/CgiDataUtilities/CgiDataUtilities.h"
#include "otsdaq/SOAPUtilities/SOAPUtilities.h"
#include "otsdaq/XmlUtilities/HttpXmlDocument.h"

#include "otsdaq/FiniteStateMachine/VStateMachine.h"
#include "otsdaq/WebUsersUtilities/RemoteWebUsers.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#include <xdaq/Application.h>
#pragma GCC diagnostic pop
#include "otsdaq/Macros/XDAQApplicationMacros.h"
#include "xgi/Method.h"

#include <toolbox/fsm/FailedEvent.h>

#include <xdaq/NamespaceURI.h>
#include <xoap/Method.h>

#include <time.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string> /*string and to_string*/
#include <vector>

namespace ots
{
// clang-format off

/// CoreSupervisorBase
///	This class should be the base class for all client otsdaq, XDAQ-based, supervisors.
///	That is, all supervisors that need web requests through the ots desktop
///		with access verified by the Gateway Supervisor,
///		or that need a state machines driven by the Gateway Supervisor.
class CoreSupervisorBase : public xdaq::Application,
						   public SOAPMessenger,
						   public CorePropertySupervisorBase,
						   public RunControlStateMachine
{
	friend class MacroMakerSupervisor;  ///< to allow MacroMakerSupervisor to call
										///< requestWrapper in Macro Maker mode

  public:
	CoreSupervisorBase(xdaq::ApplicationStub* stub);
	virtual ~CoreSupervisorBase(void);

	void destroy(void);

	unsigned int 					getSupervisorLID				(void) const { return getApplicationDescriptor()->getLocalId(); }


	/// Here are the common web request handlers:
	///	defaultPage returns the public html page
	///	request checks the login before proceeding to virtual request
	///		- All Supervisors should implement request for their actions (and they will
	/// get  the security wrapper for free)
	///		- The security setting defaults can be setup or forced by overriding
	/// setSupervisorPropertyDefaults and forceSupervisorProperties
	virtual void 					defaultPage						(xgi::Input* in, xgi::Output* out);
	/// getStandAloneDefaultPageParameters returns the stand-alone parameters of a
	/// default-page request ("&standAloneMode=1&gatewayLID=<N>&gatewayOrigin=<...>",
	/// or "" when not a stand-alone request) so defaultPage overrides can forward them to the content
	/// page in the frame src (see Desktop.openStandalone in Desktop.js).
	static std::string 				getStandAloneDefaultPageParameters	(xgi::Input* in);
	virtual void 					request							(const std::string&               requestType,
																	cgicc::Cgicc&                    cgiIn,
																	HttpXmlDocument&                 xmlOut,
																	const WebUsers::RequestUserInfo& userInfo);
	virtual void 					nonXmlRequest					(const std::string&               requestType,
																	cgicc::Cgicc&                    cgiIn,
																	std::ostream&                    out,
																	const WebUsers::RequestUserInfo& userInfo);
	virtual std::string 			getStatusProgressDetail			(void);
	virtual std::vector<
		SupervisorInfo::SubappInfo> getSubappInfo					(void) { return std::vector<SupervisorInfo::SubappInfo>(); }

  private:
	xoap::MessageReference 			workLoopStatusRequestWrapper	(xoap::MessageReference message);
	void                   			defaultPageWrapper				(xgi::Input* in, xgi::Output* out);
	void                   			requestWrapper					(xgi::Input* in, xgi::Output* out);
	xoap::MessageReference 			TRACESupervisorRequest			(xoap::MessageReference message);

  public:
	/// State Machine request handlers
	void                   			stateMachineXgiHandler			(xgi::Input* in, xgi::Output* out);
	xoap::MessageReference 			stateMachineXoapHandler			(xoap::MessageReference message);

	xoap::MessageReference 			stateMachineStateRequest		(xoap::MessageReference message);
	xoap::MessageReference 			stateMachineErrorMessageRequest	(xoap::MessageReference message);

	void 							sendAsyncExceptionToGateway		(const std::string& errMsg, bool isPauseException, bool isStopException);

	virtual xoap::MessageReference 	workLoopStatusRequest			(xoap::MessageReference message);
	virtual xoap::MessageReference 	applicationStatusRequest		(xoap::MessageReference message);
	xoap::MessageReference 			minReadyForEventGenerationStartIterationRequest(xoap::MessageReference message);
	xoap::MessageReference 			maxReadyForEventGenerationStopIterationRequest(xoap::MessageReference message);
	xoap::MessageReference 			runConditionsRequest			(xoap::MessageReference message);  ///< returns "RunConditions": JSON object merged from each state machine's getRunConditions()

	/// System transition notice from the Gateway Supervisor:
	///	before every transition the Gateway sends "GetReady" (are you ready for <transition>?),
	///	and after the transition it sends "StandDown" (<transition> completed or failed).
	///	The base class only stores the information; each supervisor may use
	///	isSystemTransitionInProgress() however it wants (e.g., to avoid lockups).
	xoap::MessageReference 			systemTransitionNotice			(xoap::MessageReference message);
	bool 							isSystemTransitionInProgress	(void) const { return systemTransitionInProgress_; }
	std::string 					getSystemTransitionName			(void) const;
	/// override to answer "not ready" to the Gateway (the Gateway asks again once per second,
	///	and after 8 seconds refuses the transition and reports this supervisor to the user)
	virtual bool 					isReadyForSystemTransition		(const std::string& /*transitionName*/, std::string& /*notReadyReason*/) { return true; }

	static const std::string SYSTEM_TRANSITION_NOTICE_COMMAND, SYSTEM_TRANSITION_NOTICE_GET_READY, SYSTEM_TRANSITION_NOTICE_STAND_DOWN, SYSTEM_TRANSITION_NOTICE_ARE_YOU_READY;

	bool 							stateMachineThread				(toolbox::task::WorkLoop* workLoop);

	virtual void 					stateInitial					(toolbox::fsm::FiniteStateMachine& fsm);
	virtual void 					statePaused						(toolbox::fsm::FiniteStateMachine& fsm);
	virtual void 					stateRunning					(toolbox::fsm::FiniteStateMachine& fsm);
	virtual void 					stateHalted						(toolbox::fsm::FiniteStateMachine& fsm);
	virtual void 					stateConfigured					(toolbox::fsm::FiniteStateMachine& fsm);
	virtual void 					inError							(toolbox::fsm::FiniteStateMachine& fsm);

	virtual void 					transitionConfiguring			(toolbox::Event::Reference event);
  protected:
	void							configureInit					(bool attemptSkipIfGroupUnchanged = false);
	void 		 					transitionConfiguringFSMs		(void);
  public:
	virtual void 					transitionHalting				(toolbox::Event::Reference event);
	virtual void 					transitionInitializing			(toolbox::Event::Reference event);
	virtual void 					transitionPausing				(toolbox::Event::Reference event);
	virtual void 					transitionResuming				(toolbox::Event::Reference event);
	virtual void 					transitionStarting				(toolbox::Event::Reference event);
	virtual void 					transitionStopping				(toolbox::Event::Reference event);
	virtual void 					enteringError					(toolbox::Event::Reference event);

	static const std::string WORK_LOOP_DONE, WORK_LOOP_WORKING;

  protected:
	WorkLoopManager             stateMachineWorkLoopManager_;
	toolbox::BSem               stateMachineSemaphore_;
	std::vector<VStateMachine*> theStateMachineImplementation_;

	/// true when the last configureInit() table group activation used non-empty
	/// merge-in or override lists (those mutate active tables after load, so a
	/// subsequent configureInit() may not skip the reload)
	bool lastActivationHadMergeOrOverride_ = false;

	/// snapshot of the 'artdaq' namespace system variables (e.g. triggerMenuTag
	/// chosen in a web GUI) at the last configureInit() activation; table plugins
	/// resolve ${OTS.artdaq.*} at activation, so a change here must defeat the
	/// redundant-activation skip even when the table group is unchanged
	std::map<std::string, std::string> lastActivationArtdaqSystemVariables_;

	/// for managing transition iterations
	std::vector<bool>       stateMachinesIterationDone_;
	std::set<unsigned int>  stateMachinesWaitingSubsystemIteration_;  ///< re-armed when the subsystem-iteration index changes
	unsigned int            lastSubsystemIterationIndexSeen_ = 0;
	unsigned int            stateMachinesIterationWorkCount_;
	unsigned int            subIterationWorkStateMachineIndex_;
	void              preStateMachineExecution(unsigned int i);
	void              postStateMachineExecution(unsigned int i);
	void              preStateMachineExecutionLoop(void);
	void              postStateMachineExecutionLoop(void);

	RemoteWebUsers 				theRemoteWebUsers_;

	/// set by the Gateway's "GetReady" notice and cleared by its "StandDown" notice
	std::atomic<bool> 			systemTransitionInProgress_{false};
	mutable std::mutex 			systemTransitionMutex_;  ///< protects systemTransitionName_
	std::string 				systemTransitionName_;

};
// clang-format on
}  // namespace ots

#endif

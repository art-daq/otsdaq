# Gateway UDP State Machine Control

Drive the Gateway FSM (Configure, Start, Halt, ...) and read status over plain
UDP, with no web GUI or DB access. Implemented by the state-changer thread in
`GatewaySupervisor.cc` (search `UDP State Changer`).

## Enable (config, not env vars)

In the Context group's GatewaySupervisorTable record, all of these must be set
together (see `configgui-udp.md` for the edit/save/activate workflow):

| Field | Value | Why |
|-------|-------|-----|
| `EnableStateChangesOverUDP` | Yes | starts the listener |
| `IPAddressForStateChangesOverUDP` | numeric IP, e.g. `127.0.0.1` | `DEFAULT` crashes the gateway |
| `PortForStateChangesOverUDP` | unused UDP port, e.g. `2014` | `0` crashes the gateway |
| `EnableApplicationStatusMonitoring` | Yes | the Gateway's own status (incl. `Failed:::`) is computed by `AppStatusWorkLoop`; without it every app stays `Not Monitored` and transition results are invisible over UDP |
| `EnableAckForStateChangesOverUDP` | optional | see Acknowledgements |

Restart `ots` after activating the new Context group. Verify with
`ss -ulnp | grep <port>` and, in `$USER_DATA/Logs/otsdaq_quiet_run-gateway-*.txt`,
the lines `Enabling state changes over UDP...` and `enableStateChanges = 1`
(the per-poll `Waiting for UDP State Changer packet on ...` line is a TRACE
detail level and is normally not in the log).

## CLI tool: ots_drive_udp_test (otsdaq-utilities)

The Gateway counterpart of `ots_mm_udp_test` (MacroMaker) and `ots_cfg_udp_test` (ConfigGUI):
it *drives* the FSM and the Gateway's queries. Source: `otsdaq-utilities/test/ots_drive_udp_test.cpp`
and the self-contained client `ots_drive_udp_interface.{h,cpp}` (POSIX sockets, no otsdaq
dependency).

```bash
ots_drive_udp_test 127.0.0.1 2014                                      # FSM names + app status table
ots_drive_udp_test 127.0.0.1 2014 status                               # app status table only
ots_drive_udp_test 127.0.0.1 2014 PhysicsRuns0 Configure defaultSystemAlias
ots_drive_udp_test 127.0.0.1 2014 PhysicsRuns0 Start                    # [runNumber] optional
ots_drive_udp_test 127.0.0.1 2014 PhysicsRuns0 Halt                     # also Stop, Pause, Resume, Initialize, Abort
ots_drive_udp_test 127.0.0.1 2014 raw Help                              # any message, prints the reply
```

After an FSM command it polls the Gateway status until the target state (`Reached Configured.`,
exit 0), a *new* `Failed:::` (status text or `statusChangeTime` changed since the command;
prints the error chain, exit 1), no change at all for 10 s (command rejected: wrong state,
unknown FSM or alias; exit 1), or the timeout (`--timeout <s>`, default 300; exit 2).
`--no-wait` only sends. `Configure` without an alias is refused before sending. The Gateway
reports a state only when every supervisor reached it, including those in other contexts.
*Verified 2026-11-11*: Configure, Start, Stop, Halt and a rejected Start (from Halted).

`ots` prints the address at launch, next to the other remote controls:
`Gateway UDP Remote Control at <ip>:<port> ...` and `at terminal: ots_drive_udp_test <ip> <port>`
(or `(status queries only: EnableStateChangesOverUDP is off)`). The address comes from the
config tables, not env vars, so the Gateway writes `$SERVICE_DATA_PATH/GatewayUDPRemoteControl.dat`
(`<ip> <port> <fsmCommandsEnabled 0|1>` once its socket is bound, or `disabled`) and `ots`
reads it (it removes the file before launching the Gateway and waits up to 10 s for it).

`ai_scripts/gateway_udp_cmd.sh` does the same with bash + python and needs no build.

## Protocol

One datagram per command, plain text, sent to the IP:port above. **Replies
longer than 1500 bytes arrive as several datagrams** (`TransceiverSocket::acknowledge`
chunks at 1500 with no gap); a status reply for a normal context is several
chunks, so a client must keep receiving until it sees `</ROOT>`. A single
`recvfrom` returns only the first chunk, cut mid-element.

| Message | Reply |
|---------|-------|
| `Help` | command list (all supported messages) |
| `GetStateMachineNames` | XML `<fsm value='...'/>` per FSM name |
| `GetRemoteAppStatus` | XML: per supervisor, in order, `name`, `id`, `status`, `time`, `stale`, ..., `progress`, `detail`, ..., `class` |
| `GetRemoteGatewayStatusXML` | same data, one `<supervisor .../>` element each |
| `GetRemoteDesktopIcons` | the Desktop icon list as the Gateway loaded it (comma separated: ..., caption, alt text, permission, unique, image, window URL with `?urn=<LID>`, folder, ...); use it to confirm a new icon after activating its Context group (no restart needed, verified 2026-12-18 on the Mu2e ots_ops system) |
| `LaunchSubsystem,<subsystem>[,<subsystem>...]` | relaunch the named remote subsystems in normal mode; `Done`, or an error text (see below) |
| `<FSMName>,<Command>[,<param>...]` | FSM transition (reply only if acks enabled) |

Find the Gateway in `GetRemoteAppStatus` by `<class value='ots::GatewaySupervisor'/>`,
not by position: its LID (and so its place in the list) is set by the XDAQ
configuration, not fixed.

Command names: `Initialize`, `Configure`, `Start`, `Pause`, `Resume`, `Stop`,
`Halt`, `Abort`. `Configure` requires the **Configuration Alias as its first
parameter**; without it the log shows
`Can only transition to Configured if a Configuration Alias parameter is provided`.
The aliases to give it: `ai_scripts/cfg_udp_list_aliases.sh -c` prints one
`<alias> <group> <key>` line per group alias of type Configuration (the Gateway UDP itself
has no alias query). Configure does not check the state machine's `SystemAliasFilter`: that
filter only shortens the list the web page offers (`addFilteredConfigAliasesToXML`).
By hand with the ConfigGUI UDP: `getActiveTableGroups` shows
`Configuration-ActiveGroupAlias` **only when** a GroupAliases entry matches the
active Configuration group; otherwise read `getGroupAliases`. `Start` takes the
run number as an optional first parameter (omitted: next number from
`$SERVICE_DATA_PATH/RunNumber/`).

```bash
ai_scripts/gateway_udp_cmd.sh 127.0.0.1 2014 PhysicsRuns0,Configure,defaultSystemAlias
ai_scripts/gateway_udp_cmd.sh 127.0.0.1 2014 PhysicsRuns0,Start,1
ai_scripts/gateway_udp_cmd.sh 127.0.0.1 2014 PhysicsRuns0,Halt
```

## Launching a subsystem: LaunchSubsystem (added 2026-12-10, not seen running yet)

`LaunchSubsystem,<subsystem>[,<subsystem>...]` relaunches remote subsystems in normal mode. It
calls `GatewaySupervisor::launchRemoteSubsystemInstances()`, the same code the Subsystem Launch
page uses through the web request `gatewayLaunchOTSInstance` (see `ots-subsystems.md`).

- **Send it to the top-level Gateway** (the one that lists the subsystem as a Remote Gateway),
  not to the subsystem itself: a subsystem that is down cannot receive a packet.
- The names are the subsystem names the top-level Gateway knows (as shown in Subsystem Launch
  and in `GetRemoteGatewayStatusXML`).
- Reply `Done` when the launch command was sent for every name. An empty list, or a name that
  is not one of this Gateway's remote subsystems, gives an error instead (the subsystems that
  did match are still launched). `Done` means the launch was requested, not that the subsystem
  is up: its status goes to "Rebooting... ", then poll the status until it is back.
- There is no login or permission check, as for every Gateway UDP command: anyone who can reach
  the UDP port can relaunch a subsystem. The Gateway log gets a warning line
  `Remote request to launch subsystem(s): ...`.
- It relaunches only remote subsystems. It cannot launch the top-level Gateway itself.

```bash
ai_scripts/gateway_udp_cmd.sh <top-level gateway ip> <udp port> LaunchSubsystem,calo
ai_scripts/gateway_udp_cmd.sh <top-level gateway ip> <udp port> LaunchSubsystem,calo,HWDev
ots_drive_udp_test <top-level gateway ip> <udp port> raw "LaunchSubsystem,calo"
```

## Acknowledgements vs status

With `EnableAckForStateChangesOverUDP=No` (default) FSM commands get **no reply**
(a "no reply" timeout is normal, not a failure). Do not rely on acks: send the
command, then poll `GetRemoteAppStatus`:

- Gateway `status`: `Initial`, `Halted`, `Configured`, `Running`, `Paused`, or a
  transition name while in progress (`progress` is the percentage).
- Success: Gateway `status` reaches the target state and the transition finishes.
- Failure: Gateway `status` starts with `Failed:::` (or `Soft-Error:::` if the
  FSM was Paused) followed by the full error chain (which supervisor, which
  front-end, root cause). The text is XML-escaped (`&apos;`, `&quot;`, `&lt;`,
  `&gt;`, `&amp;`, `&#NNN;`).
- Before the first status poll completes, or with
  `EnableApplicationStatusMonitoring=No`, apps report `UNKNOWN` / `Not Monitored`.
- Poll every few seconds; Configure can take several seconds to minutes.
- Check `$USER_DATA/Logs/otsdaq_quiet_run-gateway-*.txt` for the received
  command (`Received a remote FSM Command attempt!`, `Word[0]`, `Word[1]`) and
  the outcome (`Successfully executed state change command` or
  `UDP State Changer failed to execute command because of the following error`).

`ai_scripts/gateway_udp_cmd.sh <ip> <port> <message> [expectedState] [timeoutSeconds]`
sends the message. With `expectedState` (e.g. `Configured`) it prints the status
before sending, then polls every 3 s until that state is reached (exit 0), the
status starts with `Failed:::` (exit 1, full error printed), or it times out
(exit 2). Exit 3 means the reply had no Gateway entry, usually because
`EnableApplicationStatusMonitoring` is off. If the status was already `Failed:::`
before sending, a later `FAILED` that is identical is flagged as possibly left
over. Replies arrive as 1500-byte datagrams; the script reassembles them and finds
the Gateway by `<class>ots::GatewaySupervisor</class>`, not by position or LID.

When writing your own polling code: read datagrams until `</ROOT>` (one `recvfrom`
returns only the first 1500 bytes, which may not even contain the Gateway entry).

## Verified sequence (lite, from a clean start)

1. `ots_udp_hw_emulator` running (port 4000); `ots` started with the Context
   group enabling UDP state changes, status monitoring, IP and port.
2. `gateway_udp_cmd.sh 127.0.0.1 2014 GetStateMachineNames` lists the FSMs
   (`PhysicsRuns0`, `CalibrationRuns0`, `OtherRuns0` in the demo).
3. `gateway_udp_cmd.sh 127.0.0.1 2014 PhysicsRuns0,Configure,defaultSystemAlias Configured`
   -> `Reached Configured`; the log shows
   `Attempting Configure transition with Configuration table group name: <group>, key: <key>`
   and per-app statuses become `Configured` (apps without an FSM role, such as
   ChatSupervisor, stay `Initial`).
4. `gateway_udp_cmd.sh 127.0.0.1 2014 PhysicsRuns0,Halt Halted` returns to Halted.

Every failure met on the way (missing alias parameter, emulator down, ROOT consumer
not built in lite, alias pointing at the old group) is listed under Troubleshooting
below with its cause.

## Iterator over Gateway UDP (since 2026-11-12)

`Iterator,<command>[,<parameter>]` passes the browser Iterate window's commands to the Gateway's
Iterator and replies with its XML (send with `ots_drive_udp_test <ip> <port> raw "..."`):

| Command | Parameter |
|---------|-----------|
| `iteratePlay` | iteration plan name (a plan of the `IterateTable`; create and edit plans with `ai_scripts/iteration_plan.py`, see `iterator-plans.md` for when a change takes effect) |
| `iteratePlayGenerated` | `<fsm>;<alias>;<seconds per run>;<runs>;<keepConfiguration 0/1>;<log entry>` (`;` instead of `,`; log entry URI-encoded twice) |
| `iteratePause`, `iterateHalt` | none |
| `getIterationPlanStatus` | none; fields `current_state`, `active_plan`, `active_plan_status`, `current_command_index`/`current_number_of_commands`, `current_command_type`, `current_command_iteration`, `error_message`, `last_finished_plan` |

As in the browser, the Iterator may not take over a state machine another window drives (the
UDP state changer itself is allowed). A generated plan needs no plan tables: Configure with the
alias, then `<runs>` runs of `<seconds>` (Start, wait, Stop).

Verified in ots maxlite 2026-11-12 with two contexts (main + `projectContext`):
`raw "Iterator,iteratePlayGenerated,PhysicsRuns0;litedefaultSystemAlias;10;2;0;maxlite%2520iterator%2520test"`
ran Configure, Start, Stop, Start, Stop in all applications of both contexts and finished in
~27 s (`last_finished_plan=---GENERATED_PLAN---`, state Configured).

## Troubleshooting

- `Skipping potential FSM Command because enableStateChanges=false`: enable flag
  not active in the running Context group (restart after activation).
- Configure fails on a front end with `Timeout period of 5 seconds reached`
  `127.0.0.1 : 4000`: the hardware emulator is not running. `ots` does not launch
  it (only the hard kill, `ots -K`, stops it); start `ots_udp_hw_emulator` from
  `local/install/bin` first.
- Configure fails on a ROOT consumer (e.g. DQM) in the lite build: those plugins
  are not built in lite; disable that consumer in the Configuration group.
- Wrong state errors (`Can only transition to Configured if the current state is
  Initial or Halted`): Halt first.
- `Failed:::` status stays until the next successful transition; Halt or retry to
  clear it.

## Config changes and the alias must follow the group

Which restart a change needs is in "Applying Active Context changes" below.
`ai_scripts/apply_config_reload.sh <fsm> [<alias>]` runs Halt, Shutdown, Startup, Initialize (and Configure) and stops at the first failure; `ai_scripts/gateway_log_events.sh` prints the Gateway log lines of these steps (remote commands, transitions, the Configure group and key, `Error - ` rejections). The model behind aliases and Backbone keys: `configuration-model.md`.


- Activating a new Configuration group over ConfigGUI UDP does not reload it in
  already-running supervisors: Configure keeps using the group loaded at startup
  (the old consumer/plugin error repeats). Restart `ots` after changing any group
  (observed 2026-11-02 with a total restart; see the matrix below for lighter options).
- (`ai_scripts/cfg_udp_set_alias.sh <alias>` does the two steps below; `configgui-udp.md` has the whole sequence. The Gateway picks up a new Backbone through Halt, Shutdown, Startup, Initialize, with no `ots` restart: verified 2026-11-14.)
- `Configure,<alias>` resolves the alias through the **active Backbone group**,
  not the latest `GroupAliasesTable`. A new Configuration group is ignored until
  (1) `setGroupAliasInActiveBackbone groupAlias=<alias> groupName=<group> groupKey=<newKey>`
  saves a new `GroupAliasesTable` version, AND (2) that version goes into a new
  Backbone group that is activated: `saveNewTableGroup groupName=<backbone>
  tableList=GroupAliasesTable,<newVer>,VersionAliasesTable,<ver>,` then
  `activateTableGroup`. Skipping (2) leaves the Gateway on the old key; confirm
  with the log line `Attempting Configure transition with Configuration table
  group name: <group>, key: <key>`. The Backbone is read at startup, so restart.
- Disabling a plugin that is not built in lite (e.g. `DemoDQMHistosConsumer`):
  set `Status=Off` on its record (e.g. `DB1Consumer1`) in `DataProcessorTable`
  (edit, saveSpecificTable, saveNewTableGroup on the Configuration group,
  activateTableGroup, repoint the alias, restart).
- Start `ots_udp_hw_emulator` before Configure; `ots` does not start it.

## Applying Active Context changes: total restart vs Shutdown/Startup vs App Status relaunch

Three ways to make running processes follow a newly activated Context group. They renew
different things; pick the lightest one that covers the change.

**Desktop icons need none of them:** a `DesktopIconTable` change shows on the Desktop after a page
refresh, within a couple of minutes of `activateTableGroup` (verified 2026-12-18 on the Mu2e ots_ops system; see
`configgui-udp.md`, "Desktop icons").

### How to run each

1. **Total restart**: every process is recreated, everything is renewed.
   - terminal: `echo Y | ots -k` then `ots` (`-k` asks "Are you sure"; for a script use
     `nohup ots > /tmp/ots_run.log 2>&1 &`), or `kx; ots` interactively.
   - GUI: App Status window, relaunch button (request `gatewayLaunchOTS`, ots action
     `LAUNCH_OTS` on every context host: kill all and relaunch; keeps login sessions).
   - ends at `Initial` for the whole system.
2. **Shutdown -> Startup** (FSM transitions; the Gateway process keeps running).
   - Shutdown is allowed from `Halted`, `Failed` or (since 2026-11-16) `Initial`
     (`Configured`/`Running`: Halt first). Startup goes `Shutdown` -> `Initial`, then Initialize.
   - UDP: `ots_drive_udp_test <ip> <port> <FSM> Shutdown`, then `... Startup`, then
     `... Initialize`. GUI: the State Machine window buttons.
   - Shutdown writes `OTS_APP_SHUTDOWN` to every context host's ots action file: the ots
     script kills all **non-gateway** contexts. Startup writes `OTS_APP_STARTUP`: they are
     relaunched. Measured 2026-11-11: Startup takes ~17 s; the 2016 context came back with a
     new pid, all apps at `Initial`.
3. **App Status relaunch of a context** (no FSM transition).
   - GUI only: App Status window, the restart button on a context row (request
     `restartApps&contextName=<ContextUID>`, handled by the Gateway over HTTP; no UDP form).
   - It sends `OTS_APP_SHUTDOWN` then `OTS_APP_STARTUP` to the ots script on **that
     context's host**, which kills and relaunches **all non-gateway contexts on that host**
     (the button says "restarting server ... for 'non-gateway apps'"), not only the chosen
     one. The Gateway's own context is never relaunched this way.
   - The Gateway FSM state is unchanged; relaunched apps come up `Initial`, out of step with
     a Configured/Running system: Halt (and Initialize/Configure) to re-align them.

### What is renewed to match the Active Context

| Gateway feature / process | Total restart | Shutdown -> Startup | App Status relaunch |
|---------------------------|:---:|:---:|:---:|
| Non-gateway context processes (their apps reload all active groups when they start) | yes | yes, all hosts | yes, all non-gateway contexts on that host |
| Context **layout** of non-gateway contexts: contexts/apps added or removed, host/port, LID | yes | **yes (since 2026-11-17, not yet verified on a run)**; see [app-list-constructor-and-startup.md](app-list-constructor-and-startup.md) | **no** |
| Context layout of the Gateway's own context (apps in its process, its host/port/LID), class change of an existing LID | yes | no | no |
| Gateway configuration manager (its table lookups, Backbone/aliases, Desktop icons) | yes | yes (`cfgMgr->init()`) | yes (`cfgMgr->init()`) |
| Gateway UDP listener: `EnableStateChangesOverUDP`, IP/port, ack/login verification, `GatewayUDPRemoteControl.dat` | yes | **yes (since 2026-11-11)** | no |
| App status monitoring on/off and its two threads | yes | **yes (since 2026-11-11)** | no |
| Gateway request permissions (properties of the Gateway app: `UserPermissionsThreshold`, groups allowed, ...) | yes | **yes (since 2026-11-11, reloaded during Startup)** | no |
| Gateway list of apps it commands and monitors (`allSupervisorInfo_`) | yes | **yes (since 2026-11-17: rebuilt from the active Context during Startup)** | no |
| Apps in the Gateway's own context (ConfigGUI, MacroMaker, Visualizer, ... in `mainContext`) | yes | no (process kept; their permissions reset at their own Initialize) | no |
| Env-var features (`OTS_MACROMAKER_UDP_*`, `OTS_CONFIG_UDP_*`, `OTSDAQ_*_DISK_MINIMUM`, `OTS_PORT_TRANSLATION_MAP_FILE`, `OTS_LOG_*`) | yes (env of the new processes) | no | no (relaunched contexts get the ots script's env) |
| Web users / security mode | yes | no | no |
| FSM state | -> `Initial` | -> `Initial` | unchanged (relaunched apps `Initial`) |
| `ots_udp_hw_emulator` and other external processes | no | no | no |

How the layout is renewed at Startup (since 2026-11-17; before that it needed a total restart):
the Gateway rewrites `XDAQConfigurations/otsConfiguration_CMake_Run.xml` from the active Context
when its configuration manager initializes, copies it to the ots script's `ots.xml`, commands the
scripts, registers apps that are new to the Context with its XDAQ process, and rebuilds
`allSupervisorInfo_`. Details, limits (Gateway's own context, other supervisors' lists) and the
open verification list are in [app-list-constructor-and-startup.md](app-list-constructor-and-startup.md).
The App Status relaunch of one context still launches from the existing `ots.xml`.

What Startup does in the Gateway (since 2026-11-11, `GatewaySupervisor::transitionStartingUp`):
stop the UDP state changer and both app status threads (`stopBackgroundWorkLoops()`: they exit at
their next pass, joined so the UDP port is released), re-initialize the configuration manager and
send `OTS_APP_STARTUP` (`launchStartOTSCommand`), rebuild the list of apps from the active Context
(`rebuildFromActiveContext`, since 2026-11-17), start the threads again from the reloaded
`GatewaySupervisorTable` (`startBackgroundWorkLoops()`), and reload the request permissions right
there (`reloadSupervisorProperties()`: reset and load, so a property error fails Startup instead of
surfacing on a later request). If sending the command or the rebuild fails, the threads are restarted anyway and
the permissions are left as they were.
The Gateway's own Initialize does **not** reset its permissions (other supervisors do, in
`CoreSupervisorBase::transitionInitializing`).

App status during Shutdown/Startup: before 2026-11-11 the app status thread treated the apps that
Shutdown deliberately kills as crashed ("Did a supervisor crash? Failed getting status from ...")
and set the Gateway to `Failed` even though the FSM reached `Shutdown` (observed; Startup still
worked from there). Now an unreachable app is not an error while a Shutdown or Startup transition
is running, or in the `Shutdown` state.

Verification (2026-11-11, lite, rebuilt): Shutdown from Halted reached `Shutdown` in 8 s with no
"Did a supervisor crash" errors (the 2016 context was killed, its supervisor shown `UNKNOWN`).
With the Gateway UDP port changed 2014 -> 2017 in the active Context, Startup sent on 2014 moved
the listener to 2017 without a process restart (2014 released, `GatewayUDPRemoteControl.dat`
rewritten, Initial reached ~8 s after sending, 2016 context relaunched); the reverse change
moved it back to 2014. The log shows, in order: `Stopping background work loops`, both status
loops exiting at once, the UDP loop exiting within 2 s, `Starting background work loops`, and the
Gateway's `Final supervisor property settings` printed inside the transition. Before the change,
Shutdown ended in `Failed` (false crash) and Startup was rejected from `Initial`.
Not tested: that a *changed* Gateway permission takes effect (needs an authenticated browser
request); only that the properties are reloaded during Startup.

Since 2026-11-12 `ots_drive_udp_test ... Startup` follows a moved port itself: when the old
address stops answering it reads `$USER_DATA/ServiceData/GatewayUDPRemoteControl.dat` (written by
the Gateway when the listener is bound) and polls the new address ("moved from 127.0.0.1 5014 to
127.0.0.1 5017; following it"). It also keeps polling through the ~2 s with no reply while the
listener restarts, and allows 60 s (not 10 s) of unchanged status for Startup/Shutdown before
calling the command rejected (Startup stays `Shutdown` while it relaunches contexts).

Verified in ots maxlite 2026-11-12 (first_demo, one context), all over Gateway UDP with
`ots_drive_udp_test`: Configure, Start, Pause, Resume, Stop, Start, Stop, Halt, Configure, Halt
(3 s each), Shutdown (8 s), Startup (15 s), then the full cycle again; Startup with the port changed
5014 -> 5017 and back moved the listener both ways with the same Gateway process (no restart).

Verified 2026-11-15 on ots maxlite: `iteration_plan.py create TwoRuns "fsm PhysicsRuns0" "configure litedefaultSystemAlias" "label again" "run 5" "repeat again 1"` made the first Iterate group (14 member tables, saved empty where unused), a reload loaded it, and `Iterator,iteratePlay,TwoRuns` ran two 5 s runs and ended with `last_finished_plan` TwoRuns and no error.

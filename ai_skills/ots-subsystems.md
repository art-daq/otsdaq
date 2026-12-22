# Subsystems: a top-level ots and its satellite subsystems

A **top-level** ots instance controls and monitors other ots instances (**satellites**) as
*Remote Gateway subsystems*: it forwards FSM commands (Configure with a per-subsystem alias,
Start, Stop, ...), shows their status, and can relaunch them. Each instance has its own
`USER_DATA` (`Data_<name>`) and ports. All share one database, so the top level can read the
satellites' Backbone aliases. Several instances can run from one lite area.

Verified 2026-11-11 on a lite area: `top` + one satellite running side by side, top lists it, gets its
status ("Initial") and shows it in Subsystem Launch. The first relaunch failed because the path had no
`user@host:` (fixed, path fetched over scp).
Verified 2026-11-19 on a full install (v3.12.00) with `top`, `sub1` and `sub2`: the folder of each satellite on
the top-level Desktop, a satellite window opened from it, App Status, Subsystem Launch, and Configure and Start from
the top level took both satellites to Running, each with its own alias. Not verified: relaunch of a satellite with
`ssh -K`, satellites on another machine, lite. A working set can be loaded with
`source reset_ots_tutorial.sh --tutorial subsystems` (the tutorial *Multiple Subsystems in otsdaq*).

## What the top level and every satellite need (found 2026-11-19)

- `GatewaySupervisorTable/Supervisor0/EnableApplicationStatusMonitoring=Yes` at the top level. Without it the
  satellite Desktop folders are missing and its log says "Illegal missing remote icon definition".
- `EnableStateChangesOverUDP=Yes` with `IPAddressForStateChangesOverUDP` and `PortForStateChangesOverUDP`, and
  `EnableAckForStateChangesOverUDP=Yes`, in the top level **and** every satellite. Without the acknowledgement a
  forwarded command times out after 10 s ("Failure sending Remote Gateway App ... Timeout (10 s)").
- Ports that come from tables must differ by instance: the Gateway UDP port, the Console/MessageFacility
  forwarding ports, and the data path of the Configuration group (the demonstration data listens on UDP 4005, so only
  one instance can configure it: turn the DataManagerSupervisor and the front-end off in the others, or change the
  ports). A clash shows as "Socket could not initialize socket ... Port=...".
- A window opened from the top level gets `http://localhost:<main port>` from the `ots:127.0.0.1:...` icon. If the
  servers do not listen on localhost, give the top level a port translation map (`OTS_PORT_TRANSLATION_MAP_FILE`).
- `ots --wiz` of an instance needs its own port: `setup_ots_subsystems.sh` now also exports
  `OTS_WIZ_MODE_MAIN_PORT` equal to the main port.
- The demonstration waveform Visualizer (`RawDataVisualizerConsumer`) crashed Configure on a full install:
  `VisualDataManager::configure` called `setDataManager` through `dynamic_cast<DQMHistosBase*>` without a null check.
  Fixed 2026-11-19 (only DQM histogram consumers join the live list), verified live; a build without that fix needs the
  Visualizer off in every instance.

## Example layout (one host)

| Instance | USER_DATA | main port | ConfigGUI UDP | MacroMaker UDP | Gateway UDP | Console/MF UDP | Context |
|----------|-----------|-----------|---------------|----------------|-------------|----------------|---------|
| top | `Data_top` | 2115 | 2110 | 2111 | 2114 | 31000/31001 | `topContext` (FE off, satellite icon, Subsystem Launch) |
| sub1 | `Data_sub1` | 2015 | 2010 | 2011 | 2014 | 30000/30001 | `sub1Context`, Backbone `sub1Backbone` (only `sub1SystemAlias`) |
| sub2 | `Data_sub2` | 2215 | 2210 | 2211 | 2214 | 32000/32001 | `sub2Context`, Backbone `sub2Backbone` (only `sub2SystemAlias`), Configuration `sub2Config` |

`ARTDAQ_DATABASE_URI` is the same for all. Activating a group writes only the edited instance's
`$USER_DATA/ServiceData/ActiveTableGroups.cfg`, so each instance has its own active groups even
though they share one database.

## Choosing and running an instance

```bash
cd <lite-area>
source setup_ots.sh sub1 && ots           # satellite (start it first, or top shows it failing until it is up)
source setup_ots.sh top && ots            # top level; web: http://<host>:2115/urn:xdaq-application:lid=200/
source setup_ots.sh top && echo Y | ots -k   # ots -k kills only processes of $USER_DATA/
```

`setup_ots.sh <name>` sets `OTS_SETUP_TYPE`, `USER_DATA`, `OTSDAQ_DATA`, `OTS_MAIN_PORT` and the
ConfigGUI/MacroMaker UDP exports; with no or an unknown name it lists the names and returns 1.
The block comes from `../ai_scripts/setup_ots_subsystems.sh`. No build is needed. `mz_uc`
regenerates `setup_ots.sh` without the block, so rerun the script after it; `mb`/`mz` do not touch
`setup_ots.sh`. `ots` already keys its quit/lock files on `OTS_SETUP_TYPE`.

## How the top level finds a satellite (two pieces, both in the top's Context group)

1. **Desktop icon** (`DesktopIconTable`) with `WindowContentURL=ots:<ip>:<port>` where
   `<ip>:<port>` is the satellite gateway's UDP state-change socket
   (`GatewaySupervisorTable.IPAddressForStateChangesOverUDP/PortForStateChangesOverUDP`, enabled).
   Any icon URL starting `ots:` is treated as a remote gateway (`GatewaySupervisor.cc`, icon loop).
   Optional `?SetupType=<type>` (the satellite's `setup_ots.sh` argument, used to relaunch it) and
   `&LandingPage=<folder>`. `AlternateText` = the UID of the row in piece 2.
   **`FolderPath`** = the top-level Desktop folder where the satellite's icons go (they are fetched
   with `GetRemoteDesktopIcons` and placed under `<FolderPath>/<their own folder>`). With no folder
   there is **no subsystem folder**: the icons are added loose to the top-level desktop, each caption
   prefixed with `<uid> `.
2. **`SubsystemUserDataPathsTable`** row: `SubsystemUID`, `SubsystemFullName`,
   `SubsystemUserDataPath` = **`user@host:/abs/Data_<sub>`**, even on the same host. Only
   `a-z A-Z 0-9 _ - /` are allowed in the path. The top level reads the satellite's
   `ServiceData/ActiveTableGroups.cfg` through it (with `scp -o BatchMode=yes` when user/host are
   given) to find the satellite's Backbone aliases. **Relaunch** (Subsystem Launch / App Status)
   sends `LAUNCH_INSTANCE;<user>;<host>;<lite dir>;Normal;<SetupType>;<Data path>` to the top's
   `ots` action handler, which runs `ssh -K <user>@<host> ... ots_remote_instance_start <host>
   <lite dir> Normal <type>` after writing `KILL_ALL` into the satellite's
   `ServiceData/StartOTS_action_quit.cmd`. With a bare local path user and host are empty: the
   handler runs `ssh @`, which prints ssh usage, then "Remote start failed", and the satellite is not
   restarted (its uptime does not reset). Kerberos ssh/scp from the top level's account to `user@host`
   must work without a prompt (test: `ssh -K -o BatchMode=yes user@host true`). The table must
   be a **member of the top's Context group**.

`../ai_scripts/add_remote_subsystem.sh` adds both in one group and activates it. It creates the
table's first version, adds an existing version to the group, or adds a row, as needed. Restart
the top level afterwards.

**Which alias a satellite is configured with.** The top level sends `<fsm>,Configure,<alias>`
with its per-satellite *selected config alias*. The choices are the satellite's Backbone aliases
(read through piece 2), sorted. If the selection is empty or invalid, it is reset to the **first**
alias (`Resetting invalid selected_config_alias '' ... to first available` in the top's log). The GUI
(Subsystem Launch / App Status, request `setRemoteSubsystemFsmControl`, web only) stores the choice in
`$USER_DATA/ServiceData/RemoteSubsystems.txt` of the top level (`Remote Gateway Settings, file format v1.0`, then
4 lines per satellite: icon UID, `Follow FSM` | `Do Not Halt` | `Only Configure`, included `1`/`0`,
alias). The gateway reads that file back at startup only when `EnableAckForStateChangesOverUDP`
is set and `EnableStateChangesOverUDP` is not (`GatewaySupervisor.cc`, constructor). So for a
top level with UDP state changes on, **every restart falls back to the first alias**.
Seen: satellites copied from the demo share the Backbone with `defaultSystemAlias`, which sorts
first, so top configured `sub1` with the demo `defaultConfig`. The satellite then failed
loading `FEOtsUDPTemplateInterface` (`undefined symbol: typeinfo for ots::OtsUDPHardware` in this
lite build). **Fix:** give each satellite its own Backbone that offers only its own aliases,
activated only in the satellite:
`cfg_udp_edit_group.sh -w -t Backbone -g sub1Backbone -- -GroupAliasesTable/defaultSystemAlias`
(on the satellite's ConfigGUI UDP). Recover a Failed satellite with
`ots_drive_udp_test <ip> <sat gateway UDP port> <fsm> Halt`.

## Subsystem Launch page (monitor, configure/start, relaunch satellites)

Relaunch without the page: the Gateway UDP command `LaunchSubsystem,<subsystem>[,<subsystem>...]`,
sent to the top-level Gateway, does the same as the page's relaunch (see `gateway-udp-fsm.md`;
added 2026-12-10, not seen running yet).

`/WebPath/html/SubsystemLaunch.html` (otsdaq-utilities) is the top-level page for subsystems. It is
not in the demo Context; add it with
`../ai_scripts/add_desktop_icon.sh -w subsystemlaunch` (link to the Gateway, LID 200, no
`fsm_name` so the page offers a Run Type dropdown kept on the gateway in
`ServiceData/SubsystemLaunchRunType.txt`), then refresh the Desktop page: the icon shows within a couple of minutes, no
restart needed (see `configgui-udp.md`, "Desktop icons"). App Status (`add_desktop_icon.sh -w appstatus`) also lists remote subsystems.

## Creating a new instance from an existing one (recipe)

1. `cp -a Data Data_<name>` (source instance stopped or idle), then
   `setup_ots_subsystems.sh <lite-area> <name>:<main>:<cfg>:<mm> ...` listing **every** instance.
2. **Fix the launch port in the copy** when it differs from the source: `ots` reads the gateway
   port from `XDAQConfigurations/otsConfiguration_CMake_Run.xml`, which the gateway wrote with
   `${OTS_MAIN_PORT}` already resolved. Without the fix `ots` reports the source's port "already in
   use". Edit `url="http://<host>:<port>"`; every later launch rewrites it correctly.
3. Ports that come from Context tables, not from the environment, must differ per instance or the
   second one fails to bind: `GatewaySupervisorTable.PortForStateChangesOverUDP` and
   `MessageFacilityTable.WebConsoleForwardingPort0/1` (+ `QTViewerForwardingPort`). (NUMBER
   columns do accept `${ENV_VAR}` values, as `XDAQContextTable.PORT=${OTS_MAIN_PORT}` does, but no
   environment variables exist yet for these.)
4. Start the new instance **alone** (its copied table ports still collide), give it its own
   Context group with `../ai_scripts/cfg_udp_edit_group.sh -w -g <name>Context ...`, restart it.
   The old instance can run again after that. If you cannot stop the old one, `ots --wiz` runs only
   the ConfigGUI (port `OTS_WIZ_MODE_MAIN_PORT`/`OTS_MAIN_PORT`, Console ports offset), but only
   if ConfigGUI UDP is enabled in that environment.
5. For a top level: turn its `FESupervisor` Off if it drives no hardware itself, run
   `add_remote_subsystem.sh` per satellite, and `add_desktop_icon.sh -w subsystemlaunch`.

What `top` ended up with (it took several groups, each fix found along the way: the path first had no
`user@host:` and the icon had no folder; today `add_remote_subsystem.sh` does the satellite part in one go):

```bash
source setup_ots.sh top
cfg_udp_edit_group.sh -w -g topContext \
  "new:SubsystemUserDataPathsTable=sub1,Subsystem 1,username@yourhost:/path/to/ots/Data_sub1,First subsystem" \
  GatewaySupervisorTable/Supervisor0/PortForStateChangesOverUDP=2114 \
  MessageFacilityTable/MF_Entry/WebConsoleForwardingPort0=31000 \
  MessageFacilityTable/MF_Entry/WebConsoleForwardingPort1=31001 \
  MessageFacilityTable/MF_Entry/QTViewerForwardingPort=31000 \
  XDAQApplicationTable/FESupervisor/Status=Off \
  +DesktopIconTable/sub1 DesktopIconTable/sub1/Caption="Subsystem 1" \
  DesktopIconTable/sub1/AlternateText=sub1 DesktopIconTable/sub1/ImageURL=icon-Physics.gif \
  DesktopIconTable/sub1/FolderPath=sub1 \
  "DesktopIconTable/sub1/WindowContentURL=ots:127.0.0.1:2014?SetupType=sub1"
add_desktop_icon.sh -w subsystemlaunch
```

## Checking it worked (top-level gateway log `Data_top/Logs/otsdaq_quiet_run-gateway-<host>-<port>.txt`)

- `Context group 'topContext(<key>)'` - the expected Context was loaded.
- Relaunch: the top's action-handler log `<lite dir>/tmp/otsActionsHandler_<type>-<host>.<pid>` shows
  `LAUNCH_INSTANCE`, `inst_user`/`inst_host` (must not be empty) and the ssh commands. The
  gateway log shows `gatewayLaunchOTSInstance` and the `LAUNCH_INSTANCE;...` string it sent.
- `Adding new remote gateway app '<uid>'`, `Instantiating Remote Gateway App Status Socket`
  (top binds an extra UDP port, e.g. 10000) and `First good status received ... Remote subapp =
  '<uid>'`. One `New failure getting '<uid>' Remote Gateway App status` while the satellite is
  still starting is normal.
- With a bare local path, a `Local user date path identified.` DEBUG line appears every second as
  the top level polls the satellite's active groups. With `user@host:` it uses scp instead.
- `gateway_udp_cmd.sh <ip> <port> GetRemoteDesktopIcons` returns only the first part of the icon
  list, so it cannot confirm icons late in the table. Use the log or the browser.

## Pitfalls seen

- `SubsystemUserDataPathsTableInfo.xml` is not in a demo-derived `Data/TableInfo`. Saving fails
  with "Table not found with name". Copy it from `otsdaq/data-core/TableInfo/ContextGroup/` and
  restart ots (`add_remote_subsystem.sh` does the copy).
- `saveNewTableGroup` can return no key, only `<TreeErrors .../>`: warnings the GUI asks you to
  accept (e.g. Off apps linking to `DataManagerSupervisorTable`, which is not in the Context group).
  Send `ignoreWarnings=1` (`-w` in `cfg_udp_edit_group.sh` and `add_desktop_icon.sh`).
- A group that saved but was not activated is refused the next time as a "duplicate of an existing
  group key (N)". The reply also holds `<TableGroupKey value='N'/>`, so activate N.
- Parse keys with `<TableGroupKey value='` and take the first match. A looser pattern picked up
  `_0_1`, and activating that key left the running instance with **no active Context** (`-1`, in
  memory only; `ActiveTableGroups.cfg` kept the old key). Re-activate the right key.
- A `new:` edit cannot be repeated after its table exists. Use `add:<Table>=<version>` instead.

## Related

`configgui-udp.md` (request formats, first table version, Desktop icons), `gateway-udp-fsm.md`
(gateway UDP, kinds of restart), `ots-lite-architecture.md` (`mb`/`mz`/`mz_uc`, scripted start/stop).

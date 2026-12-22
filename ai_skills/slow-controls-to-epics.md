# Slow controls to EPICS: from a polled register to the Controls Dashboard

How a value read by a front-end (FE) slow-controls channel becomes an Experimental Physics and Industrial Control
System (EPICS) process variable (PV) that the Slow Controls Dashboard (plugin `EpicsInterface`) shows. This is the
experiment-independent part. Written 2026-11-16 from the code and confirmed that day on the Mu2e system; the Mu2e
setup (its IOC, table plugin, owner names, emulated hardware and the tutorial configuration) is in the Mu2e
daq-operations repository: `daq-operations/ai_skills/mu2e-slow-controls-epics.md`.

Related: `configgui-udp.md` (editing tables and groups), `gateway-udp-fsm.md` (Configure over UDP).

## Two paths that meet at the PV name

1. **Values** (every sample): `FEVInterface::slowControlsRunning()` (otsdaq/FECore/FEVInterface.cc:318) ticks once
   per second and reads a channel when `timeCounter % DelayBetweenSamplesInSeconds == 0` (:484; minimum 1 s,
   FESlowControlsChannel.cc:64). It applies `Transformation` (a TFormula, e.g. `x/100`) and calls
   `metricMan->sendMetric(<interfaceUID>:<ChannelName>)` (:612/628). The artdaq `epics` metric plugin
   (artdaq-epics-plugin epics_metric.cc) turns `.` into `:`, prepends its `channel_name_prefix` parameter and does
   `ca_put`. **If no IOC serves that PV, the value is dropped after one warning.**
   Configured in `FESupervisorTable`: `SlowControlsMetricManagerChannelNamePreamble` (the preamble) and
   `daqMetricsLink` -> a metric (plugin `epics`) -> parameter `channel_name_prefix`.
2. **The channel list** (on every Configure of the dashboard supervisor): `EpicsInterface::configure()`
   (otsdaq-epics EpicsInterface_slowcontrols.cc:1844-2199), for each table in
   `SlowControlsChannelSourceTableList` (a table plugin derived from `SlowControlsTableBase`):
   - the table plugin's `slowControlsHandlerConfig` lists the channels, and the base class writes the EPICS record
     file `$OTSDAQ_EPICS_DATA/<owner>_...dbg` (and `.csv`) (SlowControlsTableBase.cc:261-405); if the text changed,
     it rewrites the file and writes `1` to `$OTSDAQ_EPICS_DATA/dirtyFlag.txt`;
   - inserts or updates the PV in the archive database tables `channel` and `num_metadata` (only adds/updates;
     never deletes), and subscribes to it. The dashboard's channel list is `SELECT name FROM channel`.
3. **The IOC (outside otsdaq):** an EPICS soft IOC must load the generated file and be restarted when the dirty flag
   is `1`. Only then does the new PV exist and step 1's `ca_put` succeed. How and when this happens is up to the
   experiment's controls setup.

## The PV name rule (all three must match)

| Where | Name |
|---|---|
| IOC record | whatever the experiment's record template builds from the generated file, e.g. `<detector>:<preamble>:<UID>:<ChannelName>` |
| Archive DB / dashboard list | `<OTS_EPICS_OWNER, else OTS_OWNER>:<preamble>:<UID>:<ChannelName>` (SlowControlsTableBase.cc:171-215) |
| FE metric (`ca_put`) | `<channel_name_prefix>:<preamble>:<UID>:<ChannelName>` |

- Set `OTS_EPICS_OWNER` to the first part the IOC uses. If it is unset, `OTS_OWNER` is used, and when that differs
  from the IOC's name the dashboard lists PVs that no IOC serves: they are listed but never update.
- The file name must be one the IOC loads (file names are case sensitive).
- Give different subsystems different preambles, so their PVs do not collide. Two configurations that generate the
  same records into two loaded files define the same record twice.

## Adding a channel

1. A row of `FESlowControlsTable`: `FEGroupID` (the group the interface links to), `ChannelName` (UID, the last
   part of the PV), `Status On`, `ChannelDataType` (e.g. `16b`), `Units`, `UniversalInterfaceAddress`,
   `Transformation` (`x` or e.g. `x/100`), `ReadAccess Yes`, `DelayBetweenSamplesInSeconds` (e.g. `5`),
   `MonitoringEnabled Yes`.
2. Link the front-end (or sub-interface) row to that group through its `LinkToSlowControlsChannelTable`/`GroupID`.
   Every interface that links to the group gets the channel: use a new group for one interface only.
3. Turn slow controls on for that front-end, as its table plugin requires.
4. Save table versions, a new **Configuration** group key, point an alias at it (`cfg_udp_set_alias.sh`), Configure.
   Every step at once with `cfg_udp_edit_group.sh -t Configuration` (dry run with `-n`).

Which rows the table plugin puts in the file (only front-ends that are On, only analog channels in the archive list,
and so on) depends on the plugin: read its `slowControlsHandlerConfig`.

## Checking each hop

| Hop | How |
|---|---|
| FE polls | FE context log (`otsdaq_quiet_run-<host>-<port>.txt`): slow-controls loop, channel reads |
| PV in the record file | `$OTSDAQ_EPICS_DATA/<owner>_...dbg`: its time, and the records that match the channel |
| IOC restarted | `$OTSDAQ_EPICS_DATA/dirtyFlag.txt` (shared by all owners) back from `1` after the IOC restart |
| Dashboard | **Edit Attributes** channel search; **Go Live!** (see the otsdaq-web EPICS tutorial) |

## Walking the GUI headless (ff_screenshot.py)

- Desktop icons open on `click` of `a.DesktopIcons-iconLink` (not dblclick).
- State Machine draws states on a canvas: send transitions with
  `StateMachineXgiHandler?StateMachine=<Initialize|Configure|Halt|Start>&fsmName=<FSM name>`.
- Macro Maker: FE list items are `selbox-box1-option_N`; address field `addressInput`; read with the iframe's
  `callRead()` (buttons are `<button>`, text "Read").
- The dashboard is served by its own context (another port): in a headless browser its iframe cannot get the session
  from the Desktop and the window closes in about 1 s ("Login has expired"). Take dashboard pictures by hand.

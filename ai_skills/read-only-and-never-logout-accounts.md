# Read-only and never-logout user accounts

Two account types for shared displays (for example a control room screen): an account that can look at everything but
change nothing, and an account whose login never times out. How to create and manage them, and how a supervisor
says which of its requests are reads. Written from `WebUsers.{h,cc}`, `CorePropertySupervisorBase.{h,cc}`, the
supervisors' property defaults and the Desktop JavaScript (2026-12-10). **First test 2026-12-11** in the
`ots_ops_tdaq` shift area (Gateway on mu2e-cfo-01:3175), account `readonlytest` with
`allUsers:10,readOnly:1,neverLogout:1`, driven with headless Firefox (`otsdaq-web/ai_scripts/ff_screenshot.py`):
created from Desktop Settings and first login with the NAC worked; the top bar shows "(read-only)"; reads answered
(Gateway `getCurrentState`, `getDesktopIcons`, Configuration GUI `getActiveTableGroups`/`getGroupAliases`, Chat
`RefreshChat`, Console `GetConsoleMsgs`, Code Editor `readOnlycodeEditor`); writes refused with `NoPermission`
(Gateway `setUserWithLock`, Configuration GUI `clearTableCachedVersions`, Chat `SendChat`, Console
`SaveUserPreferences`, Code Editor `codeEditor`); `stateMachinePreferences&set=1` answered as a read; the cookie
stayed the same across supervisors; each login added an entry to `neverLogoutSessions.sv` and "logout others"
removed them; a session logged in at 10:23 still answered reads at 12:43 (past the normal 120 minutes) and was
still refused writes. Relaunch from Subsystem Launch (relaunch button, two confirmations, request
`gatewayLaunchOTS` to the Configuration GUI supervisor) at 14:43: the launcher restarted within about 5 seconds,
the Gateway reloaded `neverLogoutSessions.sv` and the 10:23 session still answered reads (writes still refused).
But a normal rrivera session also survived that relaunch: a relaunch through the Gateway saves all sessions
(`activeSessions.sv`), so it does not isolate the never-logout save. Kill and start (`ots` on the Gateway host,
17:42-17:43, Gateway down about 100 seconds): the never-logout session from 10:23 stayed valid and a normal rrivera
session logged in at 17:42 was gone (`NoLogin`). An open read-only Desktop kept its login and cookie through the
outage (no login prompt) and reconnected by itself.
(The Gateway's `getCurrentState` reply carries the placeholder cookie `0`; that is not a cookie change.)
General background (security mode, levels, groups, the user lock) is in
[security-and-users.md](security-and-users.md).

## What the two account types are

They are set with two **reserved permission groups** in the account's Permissions string. There is no other switch.

| Group | Effect when its level is above 0 |
|---|---|
| `readOnly` | The account is read-only: every supervisor refuses its requests unless the request type is in that supervisor's `ReadOnlyAllowedRequestTypes`. The account can never hold the user lock (not by clicking, not automatically at login) and is not counted when deciding whether a normal user is the first to log in. The Desktop shows "(read-only)" after the name and the lock icon can not be clicked. |
| `neverLogout` | Honored **only if the account is also `readOnly`** (and active in `allUsers`); otherwise ignored. The server never expires the session, the session cookie is not replaced over time, the session is saved in `UsersData/neverLogoutSessions.sv` and loaded again when the Gateway starts, and the browser keeps its login and keeps retrying when the server can not be reached. |

Details that matter:

- The refusal is made in one place, `WebUsers::checkRequestAccess`, with the answer `NoPermission`; the Gateway log
  gets an info line `Read-only user ... was refused requestType ...`.
- Requests with no user (`AutomatedRequestTypes`, used for polling) and requests that need no login
  (`AllowNoLoginRequestTypes`) are always allowed for a read-only account.
- The Gateway's `LoginRequest` and tooltip handlers do not use `checkRequestAccess`: a read-only account can log in,
  log out, and change its own "never show this tip" choices. Nothing else.
- Wiz mode ignores the read-only check.
- A never-logout session is still tied to the IP address it logged in from. A real "login expired" answer from the
  server still sends the browser to the login prompt; only a failed connection is retried.
- The cookie of a never-logout session never changes. This is accepted only because the account can not write.

## Managing the accounts

Create (admin, Desktop Settings, as for any account):

1. Username, display name, Permissions such as `allUsers:10,readOnly:1,neverLogout:1`. The group names are
   case-sensitive (`readonly:1` or `NeverLogout:1` are ordinary unknown groups and do nothing). The Permissions
   field's tooltip and the help link above the accounts table in User Settings say the same, and the help lists
   the desktop icons' permissions with suggested strings (see [security-and-users.md](security-and-users.md)).
   Level 10 in `allUsers` because the Configuration GUI needs level 10 even for reads (`*=10`); level 1 is enough
   if the account does not need to view the configuration. Add other groups as the installation's icons need them.
2. The first login uses the new account code from the accounts table and sets the password.

Change:

- Add or remove `readOnly` / `neverLogout` in the Permissions string. Read-only takes effect on the next request to
  the Gateway; other supervisors keep a short cache of the login check, so allow some seconds.
- Removing `neverLogout` (or `readOnly`) makes the normal session time limit apply at the next cleanup.

End a never-logout session: Sign out in that browser, or remove the group, or set the account inactive (level 0),
or delete the account. Deleting `neverLogoutSessions.sv` while ots is stopped also works.

Files (`$USER_DATA/ServiceData/LoginData/`): `UsersData/users.xml` (accounts and permissions), `HashesData`
(password hashes), `UsersData/neverLogoutSessions.sv` (saved never-logout sessions: cookie, IP, user).

Remote subsystems: the top Gateway sends the user's whole permissions map to a subsystem at login check, so the
reserved groups arrive there too and the account is read-only in every subsystem.

## Defining a request as read-only

Supervisor property **`ReadOnlyAllowedRequestTypes`**: the request types a read-only account may send to this
supervisor. Everything else is refused.

- Base default: `get*`.
- Format as the other request type properties: names separated by `|`, `*` is a wildcard, a leading `!` on an entry
  inverts it, names are **case-sensitive** (`get*` does not match `GetTraceLevels`).
- A request is a read only if it changes nothing: no hardware access (also no register read), no file written, no
  state or setting changed, no lock taken, no message sent to other users.

Two ways to set it:

1. In the supervisor's C++, in `setSupervisorPropertyDefaults()` (an installation can still override it) or in
   `forceSupervisorPropertyValues()` (it can not; use `addSupervisorProperty` there to keep what the installation set):

   ```cpp
   void MySupervisor::setSupervisorPropertyDefaults()
   {
       CorePropertySupervisorBase::setSupervisorProperty(
           CorePropertySupervisorBase::SUPERVISOR_PROPERTIES.ReadOnlyAllowedRequestTypes,
           "get* | loadPage | listRuns");
   }
   ```

2. Per installation, with no code change: a row in the XDAQ application property table for that supervisor with
   the property name `ReadOnlyAllowedRequestTypes` and the list as value (see `configgui-udp.md`). This **replaces**
   a default, so repeat the default entries you want to keep.

Inside a handler, `userInfo.isReadOnlyUser()` tells whether the caller is read-only, for a request that reads and
optionally writes under one name (example: Gateway `stateMachinePreferences` ignores `set=1` for a read-only user).

Checklist for a new supervisor or a new request:

1. Name pure reads `get...` and they are allowed by default; name anything that changes something differently.
2. If a `get...` request has a side effect, rename it or exclude it with a `!` entry.
3. List reads with other names in `ReadOnlyAllowedRequestTypes`.
4. Open the page as a read-only account and look in the Gateway log for `was refused requestType`.

What the shipped supervisors list:

| Supervisor | `ReadOnlyAllowedRequestTypes` | Set in | Notable requests left refused |
|---|---|---|---|
| Gateway | `get* \| get \| subsystemLaunchRunType \| stateMachinePreferences` | defaults | state machine commands, `setUserWithLock`, `accountSettings`, `setSettings`, `restartApps`, `gatewayLaunch*`, desktop icon and remote subsystem commands |
| Configuration GUI | `get* \| diff* \| findGroupsWithTable \| SearchField*` | defaults | every save, activate, alias and delete request, `versionTracking` |
| MacroMaker | `getPermission \| FElist \| getFEMacroList \| getFEMacroSequence \| loadMacros \| loadHistory \| loadFEHistory \| loadFEMacroSequences \| loadFEMacroTestPreferences` | forced (added) | `writeData`, `readData` (hardware access), `runFEMacro`, macro create/edit/delete/export, history clearing |
| Console | `GetConsoleMsgs \| PrependHistoricMessages \| LoadUserPreferences \| GetTraceLevels \| GetTriggerStatus \| GetCustomCountsAndActions` | forced (added) | `SetTraceLevels`, `EnableTRACE`, `ResetTRACE`, `SetTriggerEnable`, `GetTraceSnapshot`, `SaveUserPreferences`, custom count changes |
| Slow Controls Dashboard | `get* \| loadPage \| loadPhoebusPage \| generateUID \| userActivityHeartbeat \| poll \| uid \| isUserAdmin` | defaults | `setChannelValues`, `acknowledge*`, page creation, `saveImageFile` |
| Logbook, ECL | `get* \| RefreshLogbook \| GetCategoryList` | defaults | posting, approving, category changes |
| Run DB Viewer | `get* \| RefreshRunDbViewer \| GetRunTypeList \| RunConditionJson` | defaults | — |
| Chat | `RefreshChat \| RefreshUsers` | forced (added) | `SendChat`, `PageUser` |
| Code Editor | `readOnlycodeEditor` | defaults | `codeEditor` (write access) |
| Visualization and all others | base default `get*` | — | Visualization requests are mostly no-login requests, so they are allowed anyway (also `setUserPreferences`) |

## Troubleshooting

- **A page does not load or shows "insufficient account permissions" for the read-only account**: find the
  `was refused requestType '<name>'` line in the log of that supervisor's context. If `<name>` is a real read, add it
  to the list (property table row, or the C++ default).
- **The never-logout account still gets logged out**: is `readOnly` also set, and `allUsers` above 0? Did the
  browser's IP address change? Was the answer a real "Login has expired" (server does not know the cookie: the
  saved session file was removed or the account changed) or only a lost connection (should retry)?
- **After an ots restart the display does not come back**: check that `neverLogoutSessions.sv` exists and that the
  browser page was left open; windows inside the Desktop may need a refresh.
- **A normal user does not get the lock automatically at login**: read-only sessions are not counted, so this is
  not caused by the viewer; check whether another normal session is open or the lock is already held.

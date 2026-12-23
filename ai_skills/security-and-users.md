# Security, users and permissions

What decides who may do what in otsdaq: the security mode, the user accounts, permission levels and groups, the
per-request thresholds, the user lock, the Wiz mode access code, IP lists. Read it before telling an agent which
requests it may send, or before exposing an installation beyond localhost. Written from `WebUsers.{h,cc}`,
`WizardSupervisor.cc` and the supervisors' property defaults; the facts marked *seen* were read on the running
ots maxlite test install (2026-11-15). Nothing here was changed on a running system.

## The UDP remote controls skip all of this

The Gateway, Configuration and Macro Maker UDP remote controls (`gateway-udp-fsm.md`, `configgui-udp.md`,
`macromaker-udp.md`) have **no login**: whoever can send a UDP packet to the port acts as an automated user
(Configuration edits are attributed to the Kerberos user of `ots_cfg_udp_test`). Treat the port as the access
control: keep them on `127.0.0.1` unless you mean otherwise, never publish the port, and name the allowed addresses
in the agent's first message (`agent-first-message.md`). Everything below governs the **web** interface (browser).

## Security mode

`$USER_DATA/ServiceData/OtsWizardData/security.dat` holds one word, read at start:

| Value | Meaning |
|---|---|
| `NoSecurity` (default; also when the file is missing or unreadable) | no login: every browser user is the account `admin`; cookie codes are not checked. *Seen:* log line "The current security type is NoSecurity" |
| `DigestAccessAuthentication` | accounts with passwords (salted SHA-512), cookie codes on every request, login failure counting |

With NoSecurity, requests listed as requiring security (below) are refused in normal mode (everyone is `admin`).
Switching the mode is a Wiz mode action in the browser; the file is plain text, so an agent could write
it, but the effect after a restart was **not tested here**: do not switch a shared installation.

## Accounts and permission levels

Accounts live in `$USER_DATA/ServiceData/LoginData/UsersData/users.xml` (history and preferences next to it, session
and hash data in `HashesData`). *Seen:* a fresh install has one account, `admin`, display name `Administrator`,
permissions `allUsers:255`, **no password yet** (empty salt): in DigestAccessAuthentication mode the Gateway prints
a one-time **new account code** (NAC) for 10 s at start, which the person opening the page uses to set the password.

A user has a permission level **per group**: `<group>:<level>` pairs, always including the group `allUsers`.

How the string is read (`StringMacros::getMapFromString`, `WebUsers::modifyAccountSettings`):

- Pairs are separated by `,` (`|` and `&` also work in thresholds); spaces around names and levels are ignored.
- **Group names are case-sensitive** (plain `std::map` lookups): `allUsers`, `readOnly` and `neverLogout` must be
  written exactly so. `AllUsers:10` is a different, unknown group, and an account given only `AllUsers:10` gets
  `allUsers:10` copied in (a single named group is copied to `allUsers`); with two or more groups and no exact
  `allUsers`, the account has no `allUsers` level and can not log in.
- A plain number, e.g. `10`, is the same as `allUsers:10`.

| Level | Meaning |
|---|---|
| 0 | inactive: can not log in (also the state after too many failed logins) |
| 1 | novice |
| 10 | user (experienced: edits the configuration) |
| 100 | expert |
| 255 | admin of the group |

Two group names are reserved: `readOnly` (the account can view but change nothing and can never hold the user lock)
and `neverLogout` (its login never times out; honored only together with `readOnly`). See
[read-only-and-never-logout-accounts.md](read-only-and-never-logout-accounts.md).

Desktop icons have their own permissions string (Desktop Icon table, `permissionThresholdString`). The Gateway's
`getDesktopIcons` leaves out every icon the user can not see and sends the level `1` for the others, so the Desktop
JavaScript does **not** know the icons' permissions. The rule (`CorePropertySupervisorBase::doPermissionsGrantAccess`):
the user sees the icon if, for **at least one** group of the icon, the user's level in that same group is at least
the icon's level; an icon level of 0 blocks that group. Example: an icon with `allUsers:255, DQM:10` is seen by
admins and by any account with `DQM:10` or more.

The account help in User Settings ("Click here for help with Resetting Passwords and User Permissions" above the
accounts table, and the tooltip of each Permissions field) explains the format, case-sensitivity and the reserved
groups. Clicking the help link sends the Gateway request `getDesktopIconPermissions` (added 2026-12-23; answers
`icon_caption`, `icon_folder_path`, `icon_permissions` for **every** icon of that Gateway, whatever the user may see)
and adds the list of icon permissions, suggested account strings (`allUsers:10`; `allUsers:10, <group>:<highest
level the icons use>` per group with the icons it adds; one string that sees every icon; the read-only and
never-logout examples) and a note when icon group names differ only in case. Icons inside a remote subsystem
folder are set by that subsystem and are not listed.

Admins create, change and delete accounts in the Desktop's Settings (request `accountSettings`: createAccount,
updateAccount, deleteAccount). Rules from the code: only an admin may; the first account (`admin`) can not be modified
except that its **password can be reset by itself** (clears its salt, so a new NAC is issued); user names and display
names have minimum lengths and display names must be unique; setting an inactive account active again resets its
failure count and password (that is the unlock mechanism). Limits: 20 failed logins deactivate an account, a login
session allows 5 attempts and lasts 5 minutes, an active session cookie 120 minutes (renewed during use), an IP is
blacklisted after 200 failures.

## What a request needs: thresholds per supervisor

Each supervisor has properties (Supervisor Properties = rows of `XDAQApplicationPropertyTable`, defaults in its
C++), read with `ots_cfg_udp_test`/`configgui-udp.md` like any table:

| Property | Meaning |
|---|---|
| `UserPermissionsThreshold` | `*=<level> \| <requestType>=<level> \| ...`: the user's highest level among the allowed groups must reach it. Example (Configuration GUI default): `*=10 \| deleteTreeNodeRecords=255 \| saveTableInfo=255 \| deleteTableInfo=255`: editing needs level 10, deleting needs an admin |
| `UserGroupsAllowed` / `UserGroupsDisallowed` | restrict by group (wildcards): if allowed groups are given the user must be in one, else a disallowed group refuses |
| `RequireUserLockRequestTypes` / `CheckUserLockRequestTypes` | request types that need the **user lock** (only the user holding it may edit; Configuration GUI: all, except read-only `get*`) |
| `AutomatedRequestTypes` | request types without a user (read-only access, e.g. Configuration `get*`) |
| `AllowNoLoginRequestTypes` | request types that need no login |
| `ReadOnlyAllowedRequestTypes` | request types a **read-only account** may send (default `get*`); see [read-only-and-never-logout-accounts.md](read-only-and-never-logout-accounts.md) |
| `RequireSecurityRequestTypes` | request types refused unless security is "sufficient" (below). Code Editor: `codeEditor` (write access) |

*Seen:* the tutorial Context sets none of these properties, so the C++ defaults apply.

**Sufficient security**, for a request whose threshold is above 1 and is listed in `RequireSecurityRequestTypes`:
in **Wiz mode** the access code must have **8 or more characters** (otherwise the request is refused with
`NoPermission` and the Code Editor opens read-only); in **normal mode** the user must not be `admin` (nor the
Iterator or state-changer pseudo users): individual named accounts, i.e. DigestAccessAuthentication, for personal
accountability of edits.

## The user lock

One user at a time holds the lock for lock-protected requests (e.g. Configuration edits). A user takes it for
themselves (an admin may take it for another user); only the holder can release it, which leaves it unheld; 30
minutes of inactivity release it automatically. The holder is saved in `ServiceData/LoginData/user_with_lock.dat`
(no file: `admin`); *seen:* `admin` on the test install. A request needing the lock from another user fails until
the holder releases it.

## Wiz mode access code

`ots -w` prints a URL with a one-time code (`.../Verify?code=<code>`, also in `ServiceData/OtsWizardData/sequence.out`;
`ots_mode.sh status` prints it). The length comes from `OtsWizardData/sequence.dat` (a number, minimum 4):

| `sequence.dat` | Code |
|---|---|
| missing | 4 characters from a **fixed seed**: the same code at every start. Convenient, not a secret |
| number N >= 4 | N random letters and digits, new at every start; N >= 8 unlocks the security-required requests above |

Anyone with the URL has admin rights in Wiz mode: do not expose the Wiz port.

## IP lists and the network

`$USER_DATA/ServiceData/LoginData/ip_accept.dat` (wildcard patterns, one per line: accepted at once), `ip_reject.dat`
(refused) and the generated `ip_generated_blacklist.dat` (after repeated failures) apply to the web server.
Checked in that order: accept, reject, blacklist; an IP in none is accepted; the files are re-read every 10 minutes.
Beyond that otsdaq expects to sit behind your network's access control or a
reverse proxy that does the TLS; the web server itself speaks plain HTTP. The README mentions CILogon certificate
access for accounts; its set-up is not covered here and was not checked.

## For agents

- Ask the person for the mode and the account you may use; never change `security.dat`, `sequence.dat`, `users.xml`,
  the IP lists or the user lock on an installation you do not own.
- A `NoPermission` reply to a web request is a threshold, group, lock or security-mode refusal: the Gateway log has
  the reason ("has insufficient permissions for requestType ...: user level is X, Y required").
- To see the effective thresholds of a supervisor, its start-up log prints each property
  (`CorePropertySupervisorBase.cc` lines in the context's quiet-run log).

Not tested: DigestAccessAuthentication logins, account creation, the lock hand-over, IP lists, CILogon.

Related: `single-sign-on.md` (login through a web Single Sign-On service, next to passwords, under
`DigestAccessAuthentication`).

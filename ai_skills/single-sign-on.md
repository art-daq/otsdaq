# Single Sign-On login to a Gateway

A user who is logged in to a web Single Sign-On service gets into an ots Gateway as an existing ots
account: the one with their email, or else the one with their username. No account is ever made by
a login. Usernames and passwords keep working next to it. This file is the Gateway
side and the overall picture. The other two sides are:

- the browser (login button, Wiz mode Security Settings form):
  [single-sign-on-browser.md](single-sign-on-browser.md)
- the service the Gateway talks to (pages on the otsdaq website, their settings on the web host,
  deploying them): `otsdaq-web/ai_skills/deployment-login.md`

Status on 2026-12-18: the code of all three sides is rewritten (registered Gateway, signed
answer), **not yet built or run end to end**. Treat every "does" below as "is coded to".

## Enable it on a Gateway

Needed first:

- `OTS_OWNER` is set for the Gateway (for example `Mu2e`). It names the service address and the
  client ID; nothing is typed in.
- The Gateway's Context uses the full host name ending in `.fnal.gov` (not `localhost`, not a
  short name). The Wizard sends this name to the service as `gateway_host_name`; the service
  keeps it with the registration and refuses any other kind of name.
- Not an `OTS_MAXLITE` build (Single Sign-On is compiled out there).
- The admin who enables it has a login at the Single Sign-On service, and reaches the Wizard
  page by the full host name or, through a tunnel, as `localhost` (the service sends the browser
  back to the address the browser used, and accepts only those two kinds).

Then, in **wiz mode** (`ots --wiz`):

1. Security Settings -> Single Sign-On -> choose "Match the ots account by" (email first, then
   username / email only / username only) -> Save and Select.
2. A question appears (every time): "Are you sure you want to enable Single Sign-On? This
   will register this Gateway with the ... SSO sign-in site." Cancel changes nothing.
3. On yes a new window opens at the service (log in there if asked) and comes back saying
   "Single Sign-On is enabled". The form's status line then says "enabled, registered <date>".
4. If the service refuses (for example 5 registrations per host name per 24 hours, 10 per
   hour over all hosts), its page says why and Single Sign-On stays off. Try again later.

Restart `ots`. The login page then shows the "Sign in with SSO" button.

Every Save and Select registers again (new key, new secret, new record at the service), so the
limits of the service apply each time. On an already registered Gateway the settings are saved
and Single Sign-On is selected right away; if the new registration is refused or not finished,
the earlier one is kept and login keeps working with it. There is no way to enable it by hand:
the registration needs the browser.

To turn it off: pick another selection in wiz mode Security Settings (the file is renamed to
`oidc.conf.off`), or remove the file; restart `ots`.

## Another institution's Single Sign-On

The default service is the Fermilab one (`https://otsdaq-dev.fnal.gov/deployment-login`). An
institution with its own Single Sign-On puts a copy of the service pages behind it (steps in
`otsdaq-web/ai_skills/deployment-login.md`) and sets, in the environment of `ots` (normal and
wiz mode):

```
export OTS_SSO_SERVICE_URL=https://<its web server>/<folder with register.php and authorize.php>
```

It must start with `https://`. Registration and every login then go there, and wiz mode shows
that address. Changing the variable on a registered Gateway makes it not registered (the
registration file names its service); enable Single Sign-On in wiz mode again to register at the
new one.

## Give a person access

Single Sign-On only lets in accounts that an admin has already made (Settings window, Accounts;
see `security-and-users.md`).

- For the email rule: set the account's **Email** to the person's Single Sign-On email, written
  exactly the same (at Fermilab `<services username>@fnal.gov`, lower case). The ots username can
  then be anything.
- For the username rule: the ots **Username** must be the person's Single Sign-On username
  (at Fermilab the Services username).
- The account's permission must not be 0 (inactive). `admin`, `iterator` and `statechanger` can
  never be entered through Single Sign-On; they keep their passwords.
- To take access away: set the account inactive or remove it. Do not give two accounts the same
  email (the first one found is used).

## Log in (what a user does)

- From the Gateway: open the Gateway's login page, press "Sign in with SSO". A popup goes through
  the Single Sign-On login (no prompt if already logged in) and closes; the desktop opens.
  Popups must be allowed for the Gateway address.
- From the website: open `https://otsdaq-dev.fnal.gov/deployment-login/?owner=<OTS_OWNER>` and click the
  Gateway's link (shown only for Gateways listed in the optional `<OTS_OWNER>.conf` on the web
  host, see `otsdaq-web/ai_skills/deployment-login.md`).
- Logging out of ots does not log out of Single Sign-On: pressing the button again logs in again
  without a prompt.
- A refusal page names the email and username that were tried; the person passes that to an admin.

## The login, step by step

1. The login page asks `LoginRequest?RequestType=ssoEnabled`; the Gateway says yes when
   `$SERVICE_DATA_PATH/LoginData/oidc.conf` exists and the Gateway is registered. Only then is the
   "Sign in with SSO" button shown.
2. The button opens the Gateway's `OIDCLogin` page in a popup. The Gateway makes a one-time `state`
   (10 minutes) and sends the browser to the service's `authorize.php?owner=<OTS_OWNER>` with its
   client ID, return address, `state` and the fingerprint of its registered key.
3. The service (behind Single Sign-On) finds the registration, checks it is for this owner and
   the host of the return address, and sends the browser back to the Gateway's `OIDCCallback`
   with the username, the email, an expiry time (60 seconds) and a signature made with the
   Gateway's secret.
4. The Gateway checks the `state` (works once), the expiry and the signature. It never calls the
   service.
5. `WebUsers::attemptActiveSessionWithEmail` and/or `attemptActiveSessionWithSsoUsername` (by
   the `matchBy` rule) logs the user in. The popup reloads the window
   that opened it and closes; with no opener (entry from the website) it goes to the Gateway page.

The website-first entry is the same thing started from a link: the service's start page lists one
link per Gateway named in the owner's optional file there, each to that Gateway's `OIDCLogin`.

## Which account

- `matchBy` in `oidc.conf` (set in wiz mode Security Settings) is `both` (default), `email` or
  `username`. No account is ever created.
- `email`: exact match of the Single Sign-On email to the email of an existing ots account (its
  user settings).
- `username`: exact match of the Single Sign-On username to an existing ots username.
- `both`: email first; if email lets no account in (no match, or the matched account is refused),
  username is tried.
- Refused by either rule: no such account, an inactive account (`allUsers` permission 0), and
  `admin`, `iterator`, `statechanger`.
- The otsdaq-dev.fnal.gov pages send `SSO_EMAIL` as the email and `SSO_USERID` as the username.

## Nothing to type: what the Gateway works out

| Thing | Value |
|-------|-------|
| service address | `https://otsdaq-dev.fnal.gov/deployment-login` (`WebUsers::singleSignOnServiceAddress`) |
| override | environment variable `OTS_SSO_SERVICE_URL` (must start with `https://`) replaces the service address |
| client ID | `ots-<OTS_OWNER>` |
| return address | `<address the browser uses>/urn:xdaq-application:lid=<Gateway lid>/OIDCCallback` (`oidcGatewayReturnAddress`) |

The login page sends the address the browser uses to reach the Gateway (`gateway_address`, for
example `http://localhost:3175` through a tunnel), so the answer comes back to an address that
browser can open. Without it (the link on the website) the Gateway's context address is used.
The Gateway keeps the return address with the one-time `state` and checks the signature against
it. The Fermilab service accepts a return address only on a host name ending in `.fnal.gov`, or
on `localhost` (see "Security justification" for why that is safe).

## Files in `$SERVICE_DATA_PATH/LoginData/`

| File | Is |
|------|----|
| `oidc.conf` | the on switch, written by wiz mode; one line `matchBy = both` (or `email`, `username`). Renamed to `oidc.conf.off` when off or while a registration is waiting. Other lines of older files are ignored. |
| `oidc_gateway_private_key.pem` | this Gateway's private key (mode 600), made new at each registration; never leaves the host |
| `oidc_site_secret` | the registration (mode 600), 4 lines: key fingerprint, the secret the service signs answers with, time of registration, service address. Never copy or show it. |

Single Sign-On is on when `oidc.conf` exists and `oidc_site_secret` is good for the service
address in use. Restart `ots` after a change. To make a Gateway register again, remove
`oidc_site_secret` and enable Single Sign-On in wiz mode.

## Why the Gateway can trust the answer

The username arrives through the user's browser, and a user could type any name into the
address. So the service signs the answer (HMAC-SHA256) with a secret only it and this Gateway
have:

- the secret is made by the service at registration and sent sealed to the Gateway's public
  key, so only the Gateway's private key can open it; nobody types or sees it;
- only an admin can deliver a registration: the Wizard accepts it only with the one-time `state`
  it made when the admin pressed Save in wiz mode (otherwise any user could seal a secret of
  their own to the public key and then sign answers as anyone);
- the signature covers the owner, the return address, the `state`, the username, the email and
  the expiry, so an answer for one Gateway or one login does not work for another;
- the answer is good for 60 seconds, and the Gateway's `state` works once and for 10 minutes.

What is left to accept:

- whoever can change the service's pages or read its registrations can log in as any non-admin
  ots user of the Gateways registered there;
- on a plain http Gateway, someone watching the link sees the username and email and could use
  the answer first; https on the Gateway closes that;
- any Single Sign-On user can use up the service's daily or hourly registration slot (delays an
  admin, breaks nothing).

## Security justification

Why each rule exists, for whoever changes this later.

**What protects a login to a Gateway** (none of it depends on host names):

- The answer is signed with a secret that only the service and that one Gateway have. A user
  cannot make the signature, so a hand-typed callback is refused.
- The Gateway accepts an answer only for a `state` it made itself, once, with the return address
  it stored for that `state`, before the 60 second expiry.
- A login never makes an account and never reaches `admin`, `iterator`, `statechanger` or an
  inactive account, so the most a wrong answer could give is an existing normal account.

**Nobody proves that a Gateway is on a given host.** The return address is text in a link; the
browser or the Gateway can write anything there. The host name in a registration is a label for
the record and the limits, not proof of where the Gateway runs.

**What the return address rule of the service is for** (`*.fnal.gov` or `localhost`): it protects
the person clicking, not the Gateway. Any Single Sign-On user can register a "Gateway" and write
a link to the service. Without the rule, such a link could send a logged-in person's browser,
with their username and email, to any outside site, arriving from a trusted lab address (useful
for a fake login page). With the rule the browser can only be sent to a lab host or to the
person's own machine. Keep the rule.

**Why `localhost` is safe to accept as a return address:** `localhost` is always the machine the
browser runs on. A tunnel there is one that person set up themself; nobody else can make another
person's `localhost` point at their server. Many people reach a Gateway through a tunnel, and the
login cannot work for them otherwise. (Same reasoning as RFC 8252, which allows loopback return
addresses for desktop programs.) What is left: on a machine shared by several logged-in people,
another person could listen on the same `localhost` port, which is the same exposure any plain
http tunnel on that machine already has.

**Why only an admin in wiz mode can register:** the service's reply to a registration comes back
through a browser. The Gateway's public key is public, so if any user could deliver that reply,
they could seal a secret of their own and then sign answers as anyone. The Wizard accepts the
reply only with the one-time `state` it made when the admin pressed Save.

**Why everything on the service stays behind Single Sign-On:** the Gateway has no login at the
service, so it never calls the service. Everything travels through the user's browser, signed.
No page of the service answers without a login, and no secret is in git, in the source, or
typed by a person.

## Where the code is

| What | Where |
|------|-------|
| `OIDCLogin`, `OIDCCallback` (signature check), `oidc.conf` reader, return address | `otsdaq/GatewaySupervisor/GatewaySupervisor.cc` (search `OIDC`), inside `#ifndef OTS_MAXLITE` |
| account rules | `WebUsers::attemptActiveSessionWithEmail` and `attemptActiveSessionWithSsoUsername` in `otsdaq/WebUsersUtilities/WebUsers.cc`; the order is in `oidcCallback` |
| `ssoEnabled` reply | `WebUsers.cc` (always off under `OTS_MAXLITE`) |
| key pair, opening the seal, HMAC, service address, registration file | `WebUsers::singleSignOn...` functions in `otsdaq/WebUsersUtilities/WebUsers.cc` |
| Wiz mode selection and start of registration (`editSecurity`), return from the service (`SingleSignOnRegistered`), `getSingleSignOnSettings` | `otsdaq/WizardSupervisor/WizardSupervisor.cc` (search `SINGLE_SIGN_ON`) |

## Checks and troubleshooting

- No button on the login page: `oidc.conf` is missing in this Gateway's `LoginData` (each
  `Data_<name>` area has its own), or the Gateway is not registered (wiz mode Security Settings,
  status line), or `ots` was not restarted, or the browser has an old `DesktopLogin.js`.
- `OIDCLogin` shows a "not configured" page: same causes, or `OTS_OWNER` is empty, or
  `OTS_SSO_SERVICE_URL` does not start with `https://` or was changed after registering.
- Registration window stays on the service with a message: a limit (wait the minutes it says),
  or the Wizard address is not a full `.fnal.gov` host name or `localhost`, or the Context of
  the Gateway does not use a full `.fnal.gov` host name. Nothing was changed.
- Registration window comes back with "No registration is waiting": the Wizard was restarted,
  30 minutes passed, or the answer was already used. Select Single Sign-On again.
- The service says "This Gateway is not registered with this website" or "registered for
  another owner or another host name": the registration was removed there (not used for a
  year), or `OTS_OWNER` or the host name in the Context changed. Register again.
- "The answer was not signed by the Single Sign-On website for this Gateway": the Gateway was
  registered again while `ots` was running (restart it), or someone typed the address by hand.
- Login refused after coming back: the page names the email and username tried, and the Gateway
  log names the reason (no such account, inactive, reserved name). Most often the account's Email
  is not written exactly as the Single Sign-On email (the comparison is exact, letter case too).
- "The Single Sign-On website gave no email" with `matchBy = email`: the service sent no email.

Related: `security-and-users.md` (security modes, accounts, permission levels).

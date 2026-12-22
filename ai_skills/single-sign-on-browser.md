# Single Sign-On login: the browser side

The overall picture, the account rule and the reasons (registration, signed answer) are in
[single-sign-on.md](single-sign-on.md): read that first. The service the Gateway talks to is in
`otsdaq-web/ai_skills/deployment-login.md`. This file only says where the browser parts are: they are
in the repository `otsdaq-utilities-web` (all paths below are in it).

Status on 2026-12-18: rewritten for registration, **not yet run in a browser**.

## Login page: `otsdaq-utilities-web/WebGUI/js/DesktopLogin.js`

- The "Sign in with SSO" button is added to the login form but shown only after the Gateway
  answers `LoginRequest?RequestType=ssoEnabled` with yes (the Gateway says yes when its
  `oidc.conf` exists and it is registered with the service). A Gateway without Single Sign-On shows no button.
- `attemptOidcLogin()` opens `<Gateway>/urn:xdaq-application:lid=<lid>/OIDCLogin` in a popup. The
  browser never sees a password: the Gateway's `OIDCCallback` page writes the cookie
  code into localStorage, reloads the window that opened it and closes itself.
- Entry from the website (a link straight to `OIDCLogin`) has no opener window; the callback page
  then goes to the Gateway page itself. Nothing in otsdaq-utilities-web is needed for that.

## Wiz mode: `otsdaq-utilities-web/WebGUI/html/SecuritySettings.html`, `.../WebGUI/js/SecuritySettings.js`

- Single Sign-On is one of the security selections. Its form has one choice (match accounts by
  email first then username, email only, username only), a status line and Cancel / Save and
  Select. There is nothing else to type.
- `Request?RequestType=getSingleSignOnSettings` (XML reply: `enabled`, `matchBy`, `otsOwner`,
  `serviceAddress`, `registered`, `registeredDate`, `waitingForRegistration`) fills the form.
- `submitSingleSignOnForm()`: if the Gateway is registered it sends at once; if not, it shows the
  question inside the form (the page has its own `confirm()` function, so `window.confirm` is not
  used). `sendSingleSignOnForm()` posts `editSecurity` with `selection` and `matchBy`.
- Reply of `editSecurity` (plain text): the security selection, `Error: ...`, or
  `SingleSignOnRegister:<register address>|<return path>` when the Gateway must register.
  `editSecurityHandler()` then adds `return_address` (this page's origin + the return path) and
  loads the address in a new window. That window is opened empty during the click, before the
  request, so the browser does not block it.
- `checkSingleSignOnRegistration()` asks `getSingleSignOnSettings` every 3 seconds until
  `registered` is 1 (then shows the selection), or the window was closed, or nothing is waiting.
- The returning window shows the Wizard's own result page (`SingleSignOnRegistered` in
  `otsdaq/WizardSupervisor/WizardSupervisor.cc`); nothing in otsdaq-utilities-web draws it.

## When the button is missing

1. The Gateway has no `oidc.conf` or is not registered (select Single Sign-On in Wiz mode, restart `ots`).
2. The browser has an old `DesktopLogin.js` (reload without cache).
3. The Gateway was built before the `ssoEnabled` request existed, or is a maxlite build (always off).

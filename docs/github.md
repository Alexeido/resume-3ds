# Saving to GitHub

There is nothing to set up: the console talks directly to GitHub. There are two ways; the released
files only have the first one for now.

**Automatic GitHub** (*GitHub automático*). Scan the QR code with your phone, sign in to your account
and type the code. The app creates a private repository, `resume-3ds-saves`, on its own, and there is
nothing else to do. In exchange, the access covers **all your repositories** (read and change, not
delete) and is stored on the SD card. Outside that repository, it is only used if you
[report a problem](console.md), to open an issue here with your username.

**GitHub, one repository** (*GitHub, un repositorio*). It takes a little longer, but the access is
only for that repository:

1. In the app, choose **GitHub, un repositorio**. It shows a QR code and a code: scan it with your
   phone, sign in to your account and type the code.
2. With the other two QR codes, create a **private** repository and give Resume access to that one
   only (*Only select repositories*). The app doesn't accept public repositories.
3. On your other consoles the code is enough: the repository already shows up.

Each save is a commit, with the game and the console in the message. If two consoles save at the
same time, GitHub rejects the second one and the console checks again: nothing is lost. In the
repository, `index.txt` has the latest save of each game, `history/` the versions, `saves/` the
saves, and `library.txt` and `icons/` the games on each console.

The icons of official games you have on other consoles aren't in your repository: they come from
[3dsdb](https://github.com/ghost-land/3dsdb), a public database on GitHub, which is asked for them
without saying who you are. `icons/` holds the ones it doesn't have, such as homebrew. If one day it
stopped answering, your consoles would upload the rest too.

Keep in mind that:

- **The access token is stored on the SD card** (`/3ds/SaveSync/github.txt`). Whoever has the SD card
  can read and change that repository (with the automatic option, all of yours). You can revoke it in
  GitHub → Settings → Applications. Removing a console in *Your devices* makes it delete its own, but only when it
  next connects.
- Saves are not encrypted inside the repository.
- 30 versions of each game are kept, plus the pinned ones (up to 50). The ones that are removed stay
  in the git history, so the repository only grows. If it ever gets too big, create another one.
- Moving from a server to GitHub, or the other way round, doesn't copy the history. Each console
  uploads what it has and asks if it doesn't match.

## If you build the app

The app has to be registered with GitHub, once for everybody using that `.cia`. No secrets or keys
are needed. Whatever is left empty in `github.mk` doesn't show up in the app. The *Automatic GitHub* registration
is already there; a fork should use its own, because people see its name when they sign in.

For *Automatic GitHub*, an *OAuth App*: Settings → Developer settings → OAuth Apps → New OAuth App,
with any name and URLs, and **Enable Device Flow** ticked. Its *Client ID* goes in `GH_OAUTH_ID`.

For *GitHub, one repository*, a *GitHub App*:

1. In GitHub → Settings → Developer settings → GitHub Apps → New GitHub App: any name and homepage,
   no *Webhook*, repository permission **Contents: Read and write**, and *Any account* if other
   people are going to use it.
2. Tick **Enable Device Flow**.
3. Put the *Client ID* and the name that appears in its URL in `github.mk`, and build.

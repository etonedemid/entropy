"""entropy login: whether the computer signs you in by itself."""
import os
import re

from . import ui
from .sysu import as_root, person, read, write
from .sysu import run as call
from .ui import Stop, c

USAGE = """entropy login [auto | password]
whether the computer signs you in by itself when it starts. Alone, it says how it is now.

  auto             start straight into the desktop
  password         ask for the password first

      --json       print JSON for programs
  -h, --help       this text

locking the screen and waking up ask for the password either way.
"""
CONFIG = os.environ.get("ENTROPY_GREETD", "/etc/greetd/config.toml")
# The password prompt and the start of a session, which greetd runs.
SPLASH = "/usr/share/entropy/desktop/default/splash"


def screen(user, auto):
    """greetd's settings for a login screen with USER filled in, which signs in by itself when AUTO."""
    lines = ["# The login screen, written by entropy login: run that to change it.", "",
             "[terminal]", "vt = 1", "text_mode = false"]             # no flash of the console before the desktop
    if os.path.isfile("/etc/pam.d/entropy-login"):                    # greetd will not start when it names a missing one
        lines += ["", "[general]", 'service = "entropy-login"']
    lines += ["", "[default_session]", f'command = "{SPLASH}/greeter {user}"', 'user = "greeter"']
    if auto:
        lines += ["", "[initial_session]", f'command = "{SPLASH}/login-session"', f'user = "{user}"']
    return "\n".join(lines) + "\n"


def current():
    """(signs in by itself, user), or (None, None) when the login screen is not set up."""
    text = read(CONFIG)
    user = re.search(r'^command = "\S*/greeter ?([^"]*)"', text, re.M)
    auto = re.search(r'^\[initial_session\][^\[]*^user = "([^"]+)"', text, re.M | re.S)
    return (bool(auto), auto[1] if auto else user[1]) if user else (None, None)


def run(args):
    opts, rest = ui.options(USAGE, args)
    if rest not in ([], ["auto"], ["password"]):
        raise Stop("it is one of auto and password", "entropy login auto", 2)
    auto, who = current()
    if rest:
        missing = [x for x in (f"{SPLASH}/greeter", f"{SPLASH}/login-session") if not os.access(x, os.X_OK)]
        if missing:
            raise Stop(f"{missing[0]} is missing, so the login screen cannot be changed",
                       "entropy reverse system   goes back to when it was there, or reinstall the package that owns it")
        user = person().pw_name
        if not re.fullmatch(r"[a-z_][a-z0-9_-]*\$?", user):
            raise Stop(f"the login screen cannot take the user name {ui.clean(user)}", "names of small letters, digits, - and _ work")
        if os.geteuid() != 0:
            return as_root(["login", *rest])
        if rest == ["auto"] and call("passwd", "-S", user, check=False).stdout.split()[1:2] == ["L"]:
            ui.warn(f"{user} has no password, so a locked screen would stay locked: passwd")
        write(CONFIG, screen(user, rest == ["auto"]))
        auto, who = current()
        if auto != (rest == ["auto"]):
            raise Stop(f"{CONFIG} did not take the change", "look at it with: cat " + CONFIG)
    if opts.get("json"):
        return ui.out_json({"mode": None if auto is None else "auto" if auto else "password", "user": who})
    if auto is None:
        raise Stop("the login screen is not set up the usual way, so I cannot tell", "entropy login auto   or   entropy login password   sets it up")
    ui.done(f"the computer {'signs in ' + (who or '') + ' by itself' if auto else 'asks for the password'} when it starts")

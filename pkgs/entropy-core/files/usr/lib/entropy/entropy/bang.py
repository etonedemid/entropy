"""entropy bang: the first questions once more."""
import os

from . import ui
from .ui import Stop

USAGE = """entropy bang
begin again: the big bang, with its questions about colors, windows, keyboard and the rest.
What you answered last time is chosen already. Esc at the first question leaves everything as it is.

  -h, --help       this text
"""
COVER = "/usr/lib/entropy/boot/entropy-cover"


def run(args):
    opts, rest = ui.options(USAGE, args)
    if rest:
        raise Stop(f"entropy bang takes nothing, not '{ui.clean(rest[0])}'", "entropy bang", 2)
    if os.geteuid() == 0:
        raise Stop("the big bang is about your own desktop", "run it without sudo")
    if not os.environ.get("HYPRLAND_INSTANCE_SIGNATURE"):
        raise Stop("the big bang needs the desktop", "run it in a terminal there")
    if not os.access(COVER, os.X_OK):
        raise Stop(f"{COVER} is missing", "sudo pacman -S entropy-boot")
    os.execv(COVER, [COVER, "bang"])

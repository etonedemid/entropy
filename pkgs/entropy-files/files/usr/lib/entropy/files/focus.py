#!/usr/bin/env python3
"""focus.py PID [PROJECT]: focus the window an agent session runs in.

The window belongs to the process or to one of its parents; under tmux, to the
terminal attached to its session. Exits 3 when the process is gone, 4 when no
window shows it, 5 when Hyprland does not answer.
"""
import json
import re
import subprocess
import sys


def run(*command):
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=5).stdout
    except (OSError, subprocess.TimeoutExpired):
        return ""


def lineage(pid):
    chain = []
    while pid > 1 and pid not in chain:
        try:
            with open(f"/proc/{pid}/stat") as stat:
                parent = int(stat.read().rpartition(")")[2].split()[1])
        except (OSError, ValueError, IndexError):
            break
        chain.append(pid)
        pid = parent
    return chain


def window_of(chain, clients, project):
    """The nearest parent's window. One process can own several, so a title
    that names the project wins, then the one focused last."""
    for pid in chain:
        mine = [c for c in clients if c.get("pid") == pid]
        if mine:
            named = [c for c in mine if project and project.lower() in str(c.get("title", "")).lower()]
            return min(named or mine, key=lambda c: c.get("focusHistoryID", 0))
    return None


def behind_tmux(chain):
    """Bring the session's tmux pane forward; return the lineage of its terminal."""
    panes = run("tmux", "list-panes", "-a", "-F", "#{pane_pid} #{session_id} #{window_id} #{pane_id}")
    for line in panes.splitlines():
        fields = line.split()
        if len(fields) == 4 and int(fields[0]) in chain:
            clients = run("tmux", "list-clients", "-t", fields[1], "-F", "#{client_pid}").split()
            if not clients:
                break
            run("tmux", "select-window", "-t", fields[2])
            run("tmux", "select-pane", "-t", fields[3])
            return lineage(int(clients[0]))
    return []


def main():
    pid = int(sys.argv[1])
    project = sys.argv[2] if len(sys.argv) > 2 else ""
    chain = lineage(pid)
    if not chain:
        return 3
    try:
        clients = json.loads(run("hyprctl", "clients", "-j"))
    except ValueError:
        return 5
    window = window_of(chain, clients, project) or window_of(behind_tmux(chain), clients, project)
    address = str(window.get("address", "")) if window else ""
    if not re.fullmatch(r"0x[0-9a-f]+", address):
        return 4
    if run("hyprctl", "dispatch", f'hl.dsp.focus({{ window = "address:{address}" }})').strip() != "ok":
        if run("hyprctl", "dispatch", "focuswindow", f"address:{address}").strip() != "ok":
            return 5
    return 0


if __name__ == "__main__":
    sys.exit(main())

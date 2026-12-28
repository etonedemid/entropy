import QtQuick
import Quickshell

// Entropy covers the desktop's start with entropy-cover, a small program that carries the start-up log on
// from the console and speaks this file's protocol. This only steps aside for it.
ShellRoot { Component.onCompleted: Qt.exit(0) }

import QtQuick
import Quickshell.Services.Mpris
import Quickshell.Services.UPower
import qs.Hud

// What the lock screen tells besides the password. It is loaded by itself, so that nothing in here can keep the lock from working.
QtObject {
  readonly property var _player: {
    var all = Mpris.players.values
    for (var i = 0; i < all.length; i++) if (all[i].isPlaying && all[i].trackTitle) return all[i]
    return null
  }
  readonly property string media: _player ? [_player.trackArtist, _player.trackTitle].filter(Boolean).join(", ") : ""

  readonly property var _battery: UPower.displayDevice && UPower.displayDevice.ready && UPower.displayDevice.isLaptopBattery ? UPower.displayDevice : null
  readonly property bool battery: _battery !== null
  readonly property real charge: _battery ? _battery.percentage : 0
  readonly property bool charging: _battery !== null && (_battery.state === UPowerDeviceState.Charging || _battery.state === UPowerDeviceState.FullyCharged)

  readonly property string layout: Keyboard.layouts > 1 ? Keyboard.layout : ""
  readonly property bool firstLayout: Keyboard.first
  readonly property bool caps: Keyboard.caps
  function look() { Keyboard.read() }
}

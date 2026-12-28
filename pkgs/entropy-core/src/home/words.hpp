// Author: etonedemid
// The words the desktop of before had for its own things, without the name in front.
#pragma once
#include <string_view>
#include <utility>

namespace home::words {

// Is NAME one of the words in LIST?
constexpr bool in(std::string_view list, std::string_view name) {
    for (std::size_t at = 0; !name.empty() && (at = list.find(name, at)) != std::string_view::npos; ++at) {
        const std::size_t end = at + name.size();
        if ((at == 0 || list[at - 1] == ' ' || list[at - 1] == '\n') && (end == list.size() || list[end] == ' ' || list[end] == '\n')) return true;
    }
    return false;
}

inline constexpr std::string_view plugins = R"(active-window audio background bar battery bluetooth camera clipboard clock current dev-gallery
disk-speedtest dock dropbox elsewhen emojis fingerprint idle image-picker indicators keyboard-layout local-models lock media menu microphone
monitor mv7plus network nightlight notifications osd polkit power reminders remote-session spacer speedtest system-update tailscale tray
weather wifiqr workspace-layouts workspaces)";
inline constexpr std::string_view layers = R"(background bar bar-drag-ghost bar-mist bar-move-ghost clipboard dock dock-apps dock-preview emojis
fingerprint image-selector keyboard-panel keyboard-panel-dismiss lock-preview menu network-qr notifications osd polkit reminders
restart-cover shutdown splash)";
inline constexpr std::string_view lua = R"(path preinstalled_bindings default_gestures default_bindings monitor_panel_settings hooks)";
inline constexpr std::string_view qml = "Path ConfigDir Glyph";
inline constexpr std::string_view metadata = R"(alias aliases args examples group heredoc hidden menu name requires subcommand summary
shift_caps_compose)";
// Other people's: programs and packages that go by the old name and keep it.
inline constexpr std::string_view foreign = R"(screensaver keyring speedtest power-profiles-daemon nvim pkgs emacs install-emacs
hyprland-titlebars themes-backgrounds themes-loops themes-intros agent-local local)";
inline constexpr std::string_view endings = "json jsonc toml lua theme css svg png conf ini kdl yaml yml desktop service timer sh qml js md";

// Top entries of ~/.config and ~/.local/state that were in our folder before, and those that were in the other one.
inline constexpr std::string_view our_config = "choices goodbye.txt session";
inline constexpr std::string_view our_state = R"(adopt-offered bang-tries born btop.conf clients desktop.json discord goodbye layouts look look.lock
look.stamp look.new look.icons open-after-sleep updater windows xdg moved steps starting titlebars parked.json gpu.json agents.json)";
inline constexpr std::string_view their_config = R"(agents backgrounds bar branding camera.conf current defaults drive-keys extensions hooks icons
language plugins shell.json shell.toml themed themes)";
inline constexpr std::string_view their_state = R"(agent-accounts agent-local agents background-intro.session-id clipboard-history.json
clipboard-images current done indicators migrations monitors next-boot notifications preinstalls-removed reboot-required settings
theme-backgrounds toggles window-sizes)";

// Comments and labels as the settings files were delivered with them.
inline constexpr std::string_view delivered = R"(
# All the default Omarchy aliases and functions
# Omarchy environment (OMARCHY_PATH + PATH), needed even for non-interactive shells
# Omarchy User Template Example: Alacritty
# templates in the Omarchy default/themed/ directory. This lets you override
-- To disable every Omarchy default binding, set this in
# Omarchy binds Super+I. Leave Ctrl+Space to tmux/Herdr and other Super keys to the desktop.
-- Disable Omarchy's default touchpad gestures. Add your own in hypr/input.lua.
-- Disable all Omarchy default bindings. Add your own in hypr/bindings.lua.
-- Load Omarchy defaults.
-- Omarchy's bootstrap keeps path setup out of this user config.
-- Or disable only bindings for Omarchy's preinstalled apps/web apps while
-- Put your personal overrides in these files. They're loaded after Omarchy's
--       -- Left-click-and-drag with three fingers. Turn off Omarchy's
-- Change one of Omarchy's touchpad gestures by unsetting it first, since
-- replace Omarchy's defaults.
# Remove the include below to disconnect Kitty from Omarchy's theming system.
# Settings below override Omarchy's defaults in /etc/xdg/kitty/kitty.conf.
-- Change the default Omarchy look'n'feel.
-- Opt another application in to Omarchy's standard transparency.
-- GTK and XWayland scale, a whole number (Omarchy sets 2 until a scale is
-- Scale every monitor without a choice of its own (Omarchy picks "auto").
-- doesn't cover, and it loads after Omarchy's defaults. A choice made in the
Comment=Open files in the Omarchy default editor
// Extend the Quickshell Omarchy menu with JSONC.
# This hook is called after an Omarchy system update has been performed.
# Show the weather status notification after Omarchy has started.
)";

// This one would say something else with the new name.
inline constexpr std::pair<std::string_view, std::string_view> absent_keys{"-- Omarchy's keys for programs that Entropy does not have (HEY, Obsidian, 1Password ...) stay off.",
    "-- The keys for programs that are not here (Obsidian, 1Password ...) stay off."};

inline constexpr std::string_view environment = R"(ACPI_DEVICES ACPI_LID_PATH AGENT_ AGENT_USAGE_REFRESH_AT ALLOW_DIRECT_PACMAN ALSA_STATE AMD_GPU_MEMORY_CONF AMD_PMC_DEBUG_PATH
ARP_SYSCTL_CONF ASPIRE_16_AI_MKINITCPIO_DIR ATH12K_BOARD_STATE AUDIO_TUNING_PERSIST_DELAY AUDIO_TUNING_WAIT_DELAY
AUDIO_TUNING_WAIT_TRIES BACKGROUND_SELECTION_FILE BACKLIGHT_PATH BATTERY_STATE_DIR BIN BIN_DIR BIN_DIRS BLUECHIP_LIMINE_CONFIG_DIR
BLUETOOTH_MAIN_CONF BLUETOOTH_MIGRATION_MARKER BLUETOOTH_POWER_WAIT_SECONDS BOOT_CA_PEM BOOT_CA_SHA256 BOOT_CMDLINE_DEFAULTS
BOOT_CMDLINE_DIR BOOT_CMDLINE_ROOT BOOT_DEFER_DEFAULT BOOT_DISK_BY BOOT_EFIVARS BOOT_ESP BOOT_FSTAB BOOT_HOOKS_DIR BOOT_HWIDS
BOOT_ID_FILE BOOT_LIMINE_DROPINS BOOT_LIVE_ROOT BOOT_LOCK BOOT_LOCK_WAIT BOOT_MACHINE_ID BOOT_MAX_SNAPSHOTS BOOT_MKINITCPIO
BOOT_MODULES BOOT_PACMAN_HOOKS BOOT_REBUILD_LOCK BOOT_REBUILD_LOCK_WAIT BOOT_SIGNED_LOADER BOOT_STORE BOOT_SYSTEMD_MARKER
BOOT_SYSTEMD_PACKAGE BOOT_TEST BOOT_TOP BOOT_UKI_CONFIG BOOT_XBOOTLDR BRCMFMAC_CONF BRCMFMAC_DMI_VENDOR BRCMFMAC_MODULE
BRCMFMAC_RUN BROWSER_POLICY_DIRS CAMERA_ACCESS_TRIES CAMERA_DEVICE CAMERA_RELAY_DAEMON CAMERA_RELAY_ENV CAMERA_RELAY_SOCKET
CAMERA_TUNING_BIN CAPTIVE_DNS_STATE CGROUP_PATH CGROUP_ROOT CHROME_EXTENSION_KEYS_VAULT CLAMSHELL_BACKSTOP_SECONDS CONF_FILE
CONSOLE_FONT_DIR CPUIDLE_PATH CPUINFO_PATH CRASH_DEDUPE_SECONDS CRASH_IGNORE CUPS_BROWSED_REMOVAL_MARKER CUPS_MIGRATION_MARKER
DEBUG_BAR_ICONS DEFER_REBOOT DEVICE_TREE_MODEL DEV_PATH DGX_SPARK_BOOT_MARKER DMA_HEAP_PATH DMI_CHASSIS_TYPE_PATH DMI_DIR
DOCKER_SOCKET DRM_DEVICES DRM_PATH DT_ROOT EFIVARS FACETIMEHD_LOCK_WAIT FACETIMEHD_MODULE FACETIMEHD_PCI FACETIMEHD_PROBE_WAIT
FACETIMEHD_PROC FACETIMEHD_RUN FASTFETCH_DIR FCITX5_PACKAGED_THEME FILE FIREWALL_RULES_ONLY FIREWALL_STAMP FIRST_INSTALL
FONT_HEADLESS FORM_BACK FORM_CONSOLE_LANGUAGES FORM_DEFAULTS FORM_KEYBOARD_DEFAULT FORM_LANGUAGE FORM_SIGNAL FORM_TIMEZONE_DEFAULT
FORM_TIMEZONE_FALLBACK FPRINTD_RESUME_DST FPRINTD_RESUME_SRC FPRINTD_STOP_TIMEOUT_DST FPRINTD_STOP_TIMEOUT_SRC FSTAB_PATH
GALAXY_BOOK4_EDGE_14_INITCPIO_INSTALL_DIR GALAXY_BOOK4_EDGE_14_LIMINE_CONFIG_DIR GALAXY_BOOK4_EDGE_14_MKINITCPIO_DIR
GAME_VIBES_STUDIO GREETER_USER HIBERNATION_SWAP_FILE HID_ASUS_CONF HOSTNAME_DEFAULT HOSTNAME_PATTERN HP_OMNIBOOK_5_DMI_DIR
HP_OMNIBOOK_5_PCI_DEVICES_DIR HP_OMNIBOOK_5_PLATFORM_DEVICES_DIR HP_OMNIBOOK_5_RUN_UDEV_DIR HP_OMNIBOOK_5_UDEV_RULES_DIR
HP_OMNIBOOK_ULTRA_14_DT_ROOT HP_OMNIBOOK_X14_KR1_LEGACY_SLEEP_CONF_DIR HP_OMNIBOOK_X14_KR1_LEGACY_UDEV_RULES_DIR
HP_OMNIBOOK_X14_KR1_PCI_DEVICES_DIR HP_OMNIBOOK_X14_KR1_RUNNING_KERNEL HP_OMNIBOOK_X14_KR1_RUNTIME_SLEEP_CONF_DIR
HP_OMNIBOOK_X14_KR1_RUNTIME_UDEV_RULES_DIR HP_OMNIBOOK_X14_KR1_RUN_UDEV_DIR HP_OMNIBOOK_X14_KR1_SYSTEMD_DIR
HP_OMNIBOOK_X14_KR1_SYSTEM_SLEEP_DIR HYPRLAND_RELOAD_GUARD_PROC_ROOT HYPRLAND_RELOAD_GUARD_RUN_ROOT
HYPRLAND_RELOAD_GUARD_STATE_DIR I2C_DEVICES_PATH I2C_HID_DRIVER_PATH IDEACENTRE_MINI_MKINITCPIO_DIR IDEAPAD_SLIM5X_DRM_ROOT
IDEAPAD_SLIM5X_MKINITCPIO_DIR IDEAPAD_SLIM5X_UKI_CONFIG IMAGE_BOOT_REBUILD IMAGE_DEFERRED_HARDWARE IMAGE_ROOT IMAGE_SELECTOR_DIR
IMAGE_SELECTOR_DIRS IMAGE_SELECTOR_SELECTED IMAGE_SELECTOR_SELECTION_FILE INITCPIO_BACKEND_CMD INITCPIO_DIR INITCPIO_REBUILD_CMD
INITCPIO_ROOT INITCPIO_STATE INPUT_CLASS_PATH INPUT_ROOT INPUT_SELECTION INSTALL INSTALL_AI_CLI_BASE INSTALL_DEBUG
INSTALL_LOG_FILE INSTALL_USER IOMEM IW_BINARY KERNEL_CMDLINE KERNEL_LIMINE_CONF KERNEL_LIMINE_DROP_INS KERNEL_LOCK
KERNEL_MODULES_DIR KERNEL_MODULES_PATH KERNEL_REBUILD_MARKER KERNEL_ROOT_PATH KEYBOARD_LAYOUTS KMSCON KMSCON_FACE KMSCON_FB_NAME
KMSCON_XKB KMS_REBUILD_MARKER LANGUAGE_FILE LANGUAGE_MARKER LIFECYCLE_ROOT LIMINE_CONF LIMINE_CONFIG_DIR LIMINE_DEFAULT
LIMINE_DEFAULTS_CONF LIMINE_ENTRY_TOOL_DIR LIMINE_FUNCTIONS LIMINE_GATE LIMINE_REBUILD_MARKER LOADER LOCALE_CONF LOCALE_GEN
LOCALE_REGISTRY LOCALES_JSON LOCK_FINGERPRINT_PAM LOG_TO_STDOUT LOOK_DELAY_MS LOOK_KEYS LOOK_SCREENSHOT LOOK_SIZE LPMD_CONTROL
MEDIA_DEVICES_PATH MEMINFO MEMINFO_PATH MEM_SLEEP_PATH MENU_FONT MIGRATION_MARKER MIGRATION_STATE MIRROR MISE_CONFIG_PATH
MKINITCPIO_CONF MKINITCPIO_CONF_DIR MKINITCPIO_HOOKS_CONF MKINITCPIO_NVIDIA_CONF MODPROBE_DIR MODULES_DIR MONITOR_WATCH_PGID
MSDM_PATH N1X_BOOT_ORDER_CONF N1X_BRIGHTNESS_HOOKS_CONF N1X_CONSOLE_CONF N1X_CPPC_RULES N1X_GPU_CONF N1X_GPU_MEMORY_CONF
N1X_PROBE_UNIT N1X_PROC_CMDLINE N1X_RESCUE_HOOK N1X_RESCUE_REBUILD_MARKER N1X_USB4_ROOT_PORT_RULES NET_CLASS_PATH NET_PATH
NM_DNS_CONF NOUVEAU_DRIVER_PATH NVIDIA_MODPROBE_CONFIG OCR_LANGS OEM_COLOR OEM_DECLINED OEM_DIR OEM_EULA OEM_EULA_TITLE
OEM_INTERRUPTED OEM_KEY OEM_LOGO OEM_NAME OEM_TAGLINE OEM_TTY OMNIBOOK_3_16_CT0_MKINITCPIO_DIR OMNIBOOK_X14_MKINITCPIO_DIR
OOM_CRASH_GRACE_SECONDS OPENCLAW_ONBOARD_GATEWAY_TIMEOUT OPENCLAW_ONBOARD_SETTLE_SECONDS OPT_PATH PACKAGED_BIN_DIR
PACKAGED_THEMES_PATH PACMAN_CMDLINE PACMAN_CONF PACMAN_DB_PATH PACMAN_LOCAL_DB PACMAN_LOCK PARTS PASSWORDLESS_LOGIN_TEST_ROOT PATH
PCI_DEVICES PCI_DEVICES_PATH PKGBUILDS_DIR PKG_DEFER PKG_QUEUE_FILE PLYMOUTH_INSTALL_HOOK PMC_DEBUG_PATH POWERPROFILES_STATE_DIR
POWER_SUPPLY_PATH PROART_GPU_MEMORY_CONF PROC_CMDLINE PROC_ROOT PROG PROVISIONING_KEY QCOM_FIRMWARE_MANIFEST QUALCOMM_ASOUND_ROOT
QUALCOMM_BOOT_HOOKS_DIR QUALCOMM_DTB_DIR QUALCOMM_DTB_ROOT QUALCOMM_FIRMWARE_ROOT QUALCOMM_HIBERNATE_STATE QUALCOMM_HIBERNATE_TICK
QUALCOMM_INITCPIO_INSTALL_DIR QUALCOMM_MKINITCPIO_DIR QUALCOMM_MODPROBE_DIR QUALCOMM_PM_ASYNC QUALCOMM_SLEEP_HOOK_DIR
QUALCOMM_SLEEP_PCI_DEVICES_DIR QUALCOMM_SLEEP_RUN_UDEV_DIR QUALCOMM_SLEEP_UDEV_RULES_DIR QUALCOMM_SLEEP_WAKEUP_CLASS_DIR
QUALCOMM_SYSFS QUALCOMM_SYS_ROOT QUALCOMM_SYSTEM_CONF_DIR QUALCOMM_SYSTEMD_DIR QUALCOMM_UKI_CONFIG QUALCOMM_UKI_STUB
QUALCOMM_WATCHDOG RADXA_ORION_MKINITCPIO_DIR RASPBERRY_PI_4_LIMINE_CONFIG_DIR REALTIME_REPAIR_LOCK REALTIME_REPAIR_PENDING
REGION_FILE REGION_REGISTRY REGION_TARGET RELOAD_SKIP_REPLACED REMOVE_NOTIFY REPLACED_DIR RESERVED_USERNAMES
RESTART_HYPRCTL_PROC_ROOT RESTORE_JOURNAL RESUME_CONF_PATH RESYNC_TIME_STAMP RETIRED_INSTALLER_ARTIFACTS_MARKER ROLLCALL_ROOT ROOT
RUNNING_CMDLINE SCREENRECORD_DEBUG SCREENRECORD_DIR SCREENRECORD_USE_PORTAL SCREENSHOT_DIR SECURE_BOOT_TEST_ROOT SELF_CGROUP
SERVICE_QUEUE_FILE SESSION_ID SETS_PATH SETUP_CONTEXT SHELL_ABSENT_ATTEMPTS SHELL_IPC_TIMEOUT SHELL_READY_ATTEMPTS
SHELL_TIMEOUT_ATTEMPTS SLEEP_CONFIG_DIR SLEEP_RUN_DIR SLEEP_STATE_DIR SNAPPER_CONFIG_PATH SNAPPER_CONFIGURE_TEST SNAPPER_CONF_PATH
SNAPPER_ROOT_CONFIG SNAPPER_TEMPLATE SOUNDWIRE_DELAY SOUNDWIRE_DEVICES_PATH SOUNDWIRE_TRIES SPEEDTEST_BINARY SPLASH_
SPLASH_COLORS_PATH SPLASH_NO_KMS SPLASH_XKBLAYOUT SPLASH_XKBVARIANT SRC START_EPOCH START_TIME STARTUP_BACKGROUND
STARTUP_COVER_IMAGE STOCK_BACKGROUNDS_DIR SUDOERS_DIR SUPERGFXD_CONF SURFACE_BATTERY_DIR SURFACE_LAPTOP7_FIRMWARE_ROOT
SURFACE_LAPTOP7_MKINITCPIO_DIR SURFACE_LAPTOP8_FIRMWARE_ROOT SURFACE_LAPTOP8_MKINITCPIO_DIR SURFACE_MKINITCPIO_DIR
SURFACE_PRO11_FIRMWARE_ROOT SURFACE_PRO11_LIMINE_CONFIG_DIR SURFACE_PRO11_MKINITCPIO_DIR SURFACE_PRO11_SOC_ID
SURFACE_PRO11_UKI_CONFIG SURFACE_PRO12E_DRM_ROOT SURFACE_PRO12E_FIRMWARE_ROOT SURFACE_PRO12E_MKINITCPIO_DIR
SURFACE_PRO12E_UKI_CONFIG SURFACE_PRO12_MKINITCPIO_DIR SUSPEND_STATS_PATH SWAPS_PATH SYNAPTIC_INPUT_DEVICES SYSCTL_DIR SYS_MODULE
SYS_MODULE_PATH SYS_POWER_PATH SYS_ROOT SYSTEM_BIN_DIR SYSTEMD_DIR SYSTEMD_SYSTEM_DIR T2_FAN_CONF T2_LIMINE_CONF
T2_MKINITCPIO_CONF T2_MODULES_CONF T2_REBUILD_PENDING T2_REPAIR_MARKER T2_REPO_MARKER T2_RUNNING_CMDLINE THEME_HEADLESS
THEME_OFFLINE THEME_SKIP_BACKGROUND THEMES_PATH THEME_SYNC_FROM THEME_WAIT TITLE TOPROW_REBUILD_PENDING UDEV_DATA_PATH
UDEV_RULES_DIR UPDATE_CONFLICT UPDATE_FIRMWARE_TEST_ROOT UPDATE_FORCE UPDATE_INTERACTIVE UPDATE_LOCK_FD UPDATE_LOGGED
UPDATE_PACMAN UPDATE_RETRY UPDATE_UNATTENDED UPGRADE UPGRADE_CHANNEL UPGRADE_DEV UPGRADE_TO_QUATTRO_LIVE UPGRADE_YES UPTIME_PATH
USB_DEVICES_PATH USER_EMAIL USER_NAME USERNAME_PATTERN USER_RUNTIME_DIR UUID V4L2_RELAYD_BIN V4L_CLASS_PATH V4L_VIRTUAL_PATH
VCONSOLE VCONSOLE_CONF VCONSOLE_REBUILD_MARKER VCONSOLE_REBUILD_PENDING VIVOBOOK_S14_DRM_ROOT VIVOBOOK_S14_UKI_CONFIG
VIVOBOOK_S15_MKINITCPIO_DIR VIVOBOOK_S16_MKINITCPIO_DIR VOXTYPE_LIB_PATH WIFI_POWERSAVE_LOCK WINDOWS_DIR YOGA_FIRMWARE_ROOT
YOGA_LID_WAKE_MARKER YOGA_LID_WAKEUP YOGA_LIMINE_CONFIG_DIR YOGA_MKINITCPIO_DIR YOGA_MODULES_LOAD_DIR YOGA_REMOTEPROC_ATTEMPTS
YOGA_REMOTEPROC_ROOT YOGA_REMOTEPROC_SLEEP YOGA_SLEEP_HOOK_DIR YOGA_SYSTEMD_DIR YTDLP_DIR ZBOOK_ULTRA_G3A_LIMINE_CONFIG_DIR
ZENBOOK_A14_MKINITCPIO_DIR ZENBOOK_A14_UX3407NA_LIMINE_CONFIG_DIR ZENBOOK_A16_LIMINE_CONFIG_DIR ZENBOOK_A16_MKINITCPIO_DIR
ZENBOOK_UX3480QA_DT_ROOT ZENBOOK_UX3480QA_LIMINE_CONFIG_DIR ZENBOOK_UX3480QA_MKINITCPIO_DIR ZENBOOK_UX3480QA_NM_CONF_DIR
ZENBOOK_UX3480QA_PCI_DEVICES_DIR ZENBOOK_UX3480QA_PLATFORM_DEVICES_DIR ZENBOOK_UX3480QA_RUN_UDEV_DIR
ZENBOOK_UX3480QA_SLEEP_CONFIG_DIR ZENBOOK_UX3480QA_UDEV_RULES_DIR ZENBOOK_UX3480QA_WAKEUP_CLASS_DIR ZRAM_CONF ZRAM_DIR ZRAM_DROPIN)";
// The menu's pages of before, each with the one that has its rows today.
constexpr std::string_view pages = R"(appearance look  trigger tools  setup settings  install programs  remove programs  update programs  learn help  system leave
appearance.top-bar look.bar  appearance.workspace-layout look.workspaces  trigger.toggle switches  trigger.capture capture  trigger.share tools.send
trigger.hardware switches.devices  trigger.tests tools.network  setup.default settings.defaults  setup.plugin settings.plugins
setup.config settings.files  install.cli programs.services  install.service programs.services  install.editor programs.editors
install.style programs.themes  install.gaming programs.games  install.browser programs.browsers  install.terminal programs.terminals
remove.cli programs.services  remove.dictation programs.ai  remove.service programs.services  remove.gaming programs.games
remove.browser programs.browsers  remove.security settings.security  update.config help.repair  update.process help.repair
update.hardware help.repair  setup.idle settings.lock  install.more programs  appearance.top-bar.position look.bar
appearance.top-bar.indicators look.bar  appearance.windows.transparency look.windows  trigger.capture.screenrecord capture.record
trigger.hardware.touchpad-haptics switches.devices  setup.default.browser settings.defaults  setup.default.dictation settings.defaults
setup.default.terminal settings.defaults  setup.default.editor settings.defaults  setup.region.language settings.language
setup.network.dns settings.network  install.ai.desktop programs.ai  install.ai.cli programs.agents  install.style.font programs.fonts
install.development.javascript programs.development  install.development.php programs.development  install.development.elixir programs.development
remove.ai.desktop programs.ai  remove.ai.cli programs.agents  remove.development.javascript programs.development
remove.development.php programs.development  remove.development.elixir programs.development  setup.idle.lock settings.lock
setup.idle.screensaver settings.screensaver  setup.idle.wake settings.lock)";

}

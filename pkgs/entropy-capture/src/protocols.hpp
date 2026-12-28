// Author: etonedemid
// The parts of Wayland's protocols that we use: what may be asked of a kind of object, and what it says, each in the order of the
// protocol's own description, because that is its number. `tests/capture numbers` compares them with those descriptions.
#pragma once
#include <string_view>

namespace capture::protocol {

struct wl_display { enum Ask { sync, get_registry }; };
struct wl_registry { enum Ask { bind }; enum Say { global, global_remove }; };
struct wl_compositor { enum Ask { create_surface, create_region }; };
struct wl_shm { enum Ask { create_pool }; enum Say { format }; };
struct wl_shm_pool { enum Ask { create_buffer, destroy }; };
struct wl_buffer { enum Ask { destroy }; enum Say { release }; };
struct wl_surface {
    enum Ask { destroy, attach, damage, frame, set_opaque_region, set_input_region, commit, set_buffer_transform, set_buffer_scale, damage_buffer };
};
struct wl_region { enum Ask { destroy, add }; };
struct wl_subcompositor { enum Ask { destroy, get_subsurface }; };
struct wl_subsurface { enum Ask { destroy, set_position, place_above, place_below, set_sync, set_desync }; };
struct wl_output { enum Say { geometry, mode, done, scale, name }; };
struct wl_seat { enum Ask { get_pointer, get_keyboard, get_touch }; enum Say { capabilities, name }; };
struct wl_pointer { enum Say { enter, leave, motion, button }; };
struct wl_keyboard { enum Say { keymap, enter, leave, key, modifiers }; };
struct wl_touch { enum Say { down, up, motion, frame, cancel }; };
struct zwlr_layer_shell_v1 { enum Ask { get_layer_surface }; };
struct zwlr_layer_surface_v1 {
    enum Ask { set_size, set_anchor, set_exclusive_zone, set_margin, set_keyboard_interactivity, get_popup, ack_configure, destroy };
    enum Say { configure, closed };
};
struct zxdg_output_manager_v1 { enum Ask { destroy, get_xdg_output }; };
struct zxdg_output_v1 { enum Say { logical_position, logical_size }; };
struct wp_viewporter { enum Ask { destroy, get_viewport }; };
struct wp_viewport { enum Ask { destroy, set_source, set_destination }; };
struct wp_cursor_shape_manager_v1 { enum Ask { destroy, get_pointer }; };
struct wp_cursor_shape_device_v1 { enum Ask { destroy, set_shape }; };
struct ext_output_image_capture_source_manager_v1 { enum Ask { create_source }; };
struct ext_image_capture_source_v1 { enum Ask { destroy }; };
struct ext_image_copy_capture_manager_v1 { enum Ask { create_session }; };
struct ext_image_copy_capture_session_v1 {
    enum Ask { create_frame, destroy };
    enum Say { buffer_size, shm_format, dmabuf_device, dmabuf_format, done, stopped };
};
struct ext_image_copy_capture_frame_v1 {
    enum Ask { destroy, attach_buffer, damage_buffer, capture };
    enum Say { transform, damage, presentation_time, ready, failed };
};
struct zwlr_screencopy_manager_v1 { enum Ask { capture_output }; };
struct zwlr_screencopy_frame_v1 { enum Ask { copy, destroy }; enum Say { buffer, flags, ready, failed, damage, linux_dmabuf, buffer_done }; };
struct ext_data_control_manager_v1 { enum Ask { create_data_source, get_data_device }; };
struct ext_data_control_device_v1 { enum Ask { set_selection }; enum Say { data_offer, selection, finished, primary_selection }; };
struct ext_data_control_source_v1 { enum Ask { offer, destroy }; enum Say { send, cancelled }; };
// Hyprland's own, whose description comes with no package: its header has them in this order.
struct hyprland_lock_notifier_v1 { enum Ask { destroy, get_lock_notification }; };
struct hyprland_lock_notification_v1 { enum Ask { destroy }; enum Say { locked, unlocked }; };

}

/* Minimal wlr-layer-shell v4 client bindings. Core objects use libwayland's
 * generated interfaces. The protocol is documented at wayland.app/protocols/
 * wlr-layer-shell-unstable-v1. We do not use popups or exclusive focus. */
#ifndef TC_LAYER_SHELL_H
#define TC_LAYER_SHELL_H
#include <wayland-client.h>
static const struct wl_interface tc_layer_surface_interface;
static const struct wl_interface *tc_get_layer_types[]={&tc_layer_surface_interface,&wl_surface_interface,&wl_output_interface,NULL,NULL};
static const struct wl_message tc_shell_requests[]={
 {"get_layer_surface","no?ous",tc_get_layer_types}, {"destroy","3",NULL}
};
static const struct wl_interface tc_layer_shell_interface={"zwlr_layer_shell_v1",4,2,tc_shell_requests,0,NULL};
static const struct wl_interface *tc_popup_types[]={NULL}; /* unused xdg_popup argument */
static const struct wl_message tc_layer_requests[]={
 {"set_size","uu",NULL},{"set_anchor","u",NULL},{"set_exclusive_zone","i",NULL},
 {"set_margin","iiii",NULL},{"set_keyboard_interactivity","u",NULL},
 {"get_popup","o",tc_popup_types},{"ack_configure","u",NULL},{"destroy","",NULL},
 {"set_layer","2u",NULL}
};
static const struct wl_message tc_layer_events[]={ {"configure","uuu",NULL},{"closed","",NULL} };
static const struct wl_interface tc_layer_surface_interface={"zwlr_layer_surface_v1",4,9,tc_layer_requests,2,tc_layer_events};
#endif

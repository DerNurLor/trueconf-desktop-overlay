/* Optional diagnostic protocol: stable presentation-time v1. */
#ifndef TC_PRESENTATION_H
#define TC_PRESENTATION_H
#include <wayland-client.h>
static const struct wl_interface tc_feedback_interface;
static const struct wl_interface *tc_feedback_types[]={&wl_surface_interface,&tc_feedback_interface};
static const struct wl_message tc_presentation_requests[]={ {"destroy","",NULL},{"feedback","on",tc_feedback_types} };
static const struct wl_message tc_presentation_events[]={ {"clock_id","u",NULL} };
static const struct wl_interface tc_presentation_interface={"wp_presentation",1,2,tc_presentation_requests,1,tc_presentation_events};
static const struct wl_interface *tc_sync_output_types[]={&wl_output_interface};
static const struct wl_message tc_feedback_events[]={ {"sync_output","o",tc_sync_output_types},{"presented","uuuuuuu",NULL},{"discarded","",NULL} };
static const struct wl_interface tc_feedback_interface={"wp_presentation_feedback",1,0,NULL,3,tc_feedback_events};
#endif

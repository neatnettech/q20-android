/*
 * trackpad_probe: does the Q20 optical trackpad's motion delta appear on an
 * INPUT_PROVIDER context? The WM context sees event type 15 with BUTTONS
 * (the click) but zero POSITION/SOURCE_POSITION/JOG_COUNT/INPUT_VALUE/MOUSE
 * (NOD-33, 2026-12-19). Root grants every Screen context.
 *
 * usage: trackpad_probe            (blocks; move the trackpad, ctrl-c / slay)
 *        TRACKPAD_EVENTS=n         dump at most n events then exit
 */
#include <screen/screen.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv) {
  screen_context_t ctx = 0;
  if (screen_create_context(&ctx, SCREEN_INPUT_PROVIDER_CONTEXT) != 0) {
    fprintf(stderr, "create INPUT_PROVIDER context failed errno=%d\n", errno);
    return 1;
  }
  printf("INPUT_PROVIDER context ok; move the trackpad (slay to stop)\n");
  fflush(stdout);
  const int max = getenv("TRACKPAD_EVENTS") ? atoi(getenv("TRACKPAD_EVENTS")) : 0;
  screen_event_t ev = 0;
  screen_create_event(&ev);
  int n = 0;
  for (;;) {
    int r = screen_get_event(ctx, ev, 1000000000);  /* block up to 1s */
    if (r != 0) continue;
    int type = -1, b = 0, pos[2] = {0, 0}, src[2] = {0, 0}, jog = 0, iv = 0, wheel = 0;
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_TYPE, &type);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_BUTTONS, &b);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_POSITION, pos);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_SOURCE_POSITION, src);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_JOG_COUNT, &jog);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_INPUT_VALUE, &iv);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_MOUSE_WHEEL, &wheel);
    printf("ev type=%d buttons=%d pos=%d,%d src=%d,%d jog=%d iv=%d wheel=%d\n",
           type, b, pos[0], pos[1], src[0], src[1], jog, iv, wheel);
    fflush(stdout);
    if (max > 0 && ++n >= max) break;
  }
  return 0;
}

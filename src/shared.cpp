#include "shared.h"
#include <pico/critical_section.h>
#include <pico/util/queue.h>

static queue_t            g_cmd_queue;
static critical_section_t g_status_cs;
static SharedStatus       g_status;

void sharedInit() {
  queue_init(&g_cmd_queue, sizeof(Command), 8);
  critical_section_init(&g_status_cs);
}

bool sendCommand(const Command& c) { return queue_try_add(&g_cmd_queue, &c); }

bool sendSimple(CmdType t, float value) {
  Command c;
  c.type = t;
  c.value = value;
  return sendCommand(c);
}

bool receiveCommand(Command& c) { return queue_try_remove(&g_cmd_queue, &c); }

void publishStatus(const SharedStatus& s) {
  critical_section_enter_blocking(&g_status_cs);
  g_status = s;
  critical_section_exit(&g_status_cs);
}

SharedStatus readStatus() {
  critical_section_enter_blocking(&g_status_cs);
  SharedStatus s = g_status;
  critical_section_exit(&g_status_cs);
  return s;
}

// See gcadapter.h. The callbacks run on libusbd's own threads.
#include "gcadapter.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cell/usbd/libusbd.h>
#include <lv2/mutex.h>
#include <sysmodule/sysmodule.h>

#define VENDOR 0x057E
#define PRODUCT 0x0337
#define REPORT_SIZE 37
#define PORT_SIZE 9
#define INPUT_REPORT 0x21
#define RUMBLE_REPORT 0x11
// The adapter sends no reports before it gets this.
#define INIT_COMMAND 0x13

static sys_lwmutex_t lock;
static bool ready;
// Each attach starts a new generation; callbacks of an older one do nothing.
static unsigned gen;
static int32_t dev = -1, in_pipe = -1, out_pipe = -1;
static unsigned char* in_buf;
static unsigned char* out_buf;
static unsigned char static_in[64] __attribute__((aligned(128)));
static unsigned char static_out[64] __attribute__((aligned(128)));
static unsigned char report[REPORT_SIZE];
static bool started, out_busy;
static unsigned rumble_want, rumble_sent;

// The library's threads have small stacks: they leave their messages for the next read to print.
#define EVENTS 32
static struct {
    const char* text;
    int value;
} events[EVENTS];
static unsigned events_in, events_out;

static void lock_state(void)
{
    sysLwMutexLock(&lock, 0);
}

static void unlock_state(void)
{
    sysLwMutexUnlock(&lock);
}

static void note(const char* text, int value)
{
    lock_state();
    if (events_in - events_out < EVENTS) {
        events[events_in % EVENTS].text = text;
        events[events_in++ % EVENTS].value = value;
    }
    unlock_state();
}

// The PRX gives 32-bit addresses.
static void* prx_ptr(void* p)
{
    return (void*) (uintptr_t) (uint32_t) (uintptr_t) p;
}

static void* transfer_buffer(unsigned char* fallback, size_t size)
{
    uint32_t addr = 0;

    if (cellUsbdAllocateMemory((void**) &addr, size) != 0 || addr == 0) {
        note("no transfer memory, using a static buffer", 0);
        return fallback;
    }
    return (void*) (uintptr_t) addr;
}

static void on_in(int32_t result, int32_t count, void* arg);
static void on_out(int32_t result, int32_t count, void* arg);

static void submit_in(unsigned g)
{
    int32_t pipe, err;

    lock_state();
    pipe = g == gen ? in_pipe : -1;
    unlock_state();
    if (pipe >= 0 && (err = cellUsbdInterruptTransfer(pipe, in_buf, REPORT_SIZE, on_in, (void*) (uintptr_t) g)) != 0) {
        note("input transfer failed", err);
    }
}

// Sends the rumble state when it changed and no output transfer is under way.
static void pump_out(unsigned g)
{
    int32_t pipe = -1;
    int i;

    lock_state();
    if (g == gen && started && !out_busy && rumble_want != rumble_sent) {
        out_buf[0] = RUMBLE_REPORT;
        for (i = 0; i < PS3_GCADAPTER_PORTS; i++) {
            out_buf[1 + i] = (rumble_want >> i) & 1;
        }
        rumble_sent = rumble_want;
        out_busy = true;
        pipe = out_pipe;
    }
    unlock_state();
    if (pipe >= 0 && cellUsbdInterruptTransfer(pipe, out_buf, 1 + PS3_GCADAPTER_PORTS, on_out, (void*) (uintptr_t) g) != 0)
    {
        lock_state();
        out_busy = false;
        unlock_state();
    }
}

static void on_in(int32_t result, int32_t count, void* arg)
{
    unsigned g = (unsigned) (uintptr_t) arg;

    lock_state();
    if (g != gen) {
        unlock_state();
        return;
    }
    if (result == HC_CC_NOERR && count == REPORT_SIZE && in_buf[0] == INPUT_REPORT) {
        memcpy(report, in_buf, REPORT_SIZE);
    }
    unlock_state();
    if (result != HC_CC_NOERR) {
        lock_state();
        if (g == gen) {
            memset(report, 0, sizeof(report)); // nothing stays held down
        }
        unlock_state();
        note("input error, reads stop", result);
        return;
    }
    submit_in(g);
}

// The first output transfer is the init command; the others carry rumble.
static void on_out(int32_t result, int32_t count, void* arg)
{
    unsigned g = (unsigned) (uintptr_t) arg;
    bool first;

    lock_state();
    if (g != gen) {
        unlock_state();
        return;
    }
    out_busy = false;
    first = !started;
    if (first && result == HC_CC_NOERR) {
        started = true;
    }
    unlock_state();
    if (first) {
        note("init command", result);
        if (result == HC_CC_NOERR) {
            submit_in(g);
        }
    }
    pump_out(g);
}

static void on_config(int32_t result, int32_t count, void* arg)
{
    unsigned g = (unsigned) (uintptr_t) arg;
    UsbEndpointDescriptor* e = NULL;
    int32_t d, in = -1, out = -1, err;

    lock_state();
    d = g == gen ? dev : -1;
    unlock_state();
    if (d < 0) {
        return;
    }
    if (result != HC_CC_NOERR) {
        note("set configuration failed", result);
        return;
    }
    while ((e = prx_ptr(cellUsbdScanStaticDescriptor(d, e, USB_DESCRIPTOR_TYPE_ENDPOINT))) != NULL) {
        if ((e->bmAttributes & USB_ENDPOINT_TRANSFER_TYPE_BITS) != USB_ENDPOINT_TRANSFER_TYPE_INTERRUPT) {
            continue;
        }
        if (e->bEndpointAddress & USB_ENDPOINT_DIRECTION_IN) {
            if (in < 0) {
                in = cellUsbdOpenPipe(d, e);
            }
        } else if (out < 0) {
            out = cellUsbdOpenPipe(d, e);
        }
    }
    note("input pipe", in);
    note("output pipe", out);
    if (in < 0 || out < 0) {
        return;
    }
    lock_state();
    if (g == gen) {
        in_pipe = in;
        out_pipe = out;
        out_busy = true;
        out_buf[0] = INIT_COMMAND;
    }
    unlock_state();
    if ((err = cellUsbdInterruptTransfer(out, out_buf, 1, on_out, (void*) (uintptr_t) g)) != 0) {
        note("init command failed", err);
    }
}

static int32_t probe(int32_t dev_id)
{
    return CELL_USBD_PROBE_SUCCEEDED;
}

static int32_t attach(int32_t dev_id)
{
    UsbConfigurationDescriptor* config;
    int32_t ctrl;
    unsigned g;

    lock_state();
    if (dev >= 0) {
        unlock_state();
        note("a second adapter is ignored", dev_id);
        return CELL_USBD_ATTACH_FAILED;
    }
    dev = dev_id;
    g = ++gen;
    in_pipe = out_pipe = -1;
    started = out_busy = false;
    rumble_want = rumble_sent = 0;
    memset(report, 0, sizeof(report));
    unlock_state();

    config = prx_ptr(cellUsbdScanStaticDescriptor(dev_id, NULL, USB_DESCRIPTOR_TYPE_CONFIGURATION));
    ctrl = cellUsbdOpenPipe(dev_id, NULL);
    note("attach", dev_id);
    note("control pipe", ctrl);
    if (config == NULL || ctrl < 0 ||
        cellUsbdSetConfiguration(ctrl, config->bConfigurationValue, on_config, (void*) (uintptr_t) g) != 0)
    {
        note("attach failed", dev_id);
        lock_state();
        dev = -1;
        unlock_state();
        return CELL_USBD_ATTACH_FAILED;
    }
    return CELL_USBD_ATTACH_SUCCEEDED;
}

static int32_t detach(int32_t dev_id)
{
    lock_state();
    if (dev_id == dev) {
        dev = -1;
        gen++;
        in_pipe = out_pipe = -1;
        started = false;
        memset(report, 0, sizeof(report));
    }
    unlock_state();
    note("detach", dev_id);
    return CELL_USBD_DETACH_SUCCEEDED;
}

void ps3_gcadapter_init(void)
{
    // Static: the library may keep the address.
    static CellUsbdLddOps ops = { "gcadapter", probe, attach, detach };
    sys_lwmutex_attr_t attr;
    int32_t err;

    memset(&attr, 0, sizeof(attr));
    attr.attr_protocol = SYS_LWMUTEX_PROTOCOL_PRIO;
    attr.attr_recursive = SYS_LWMUTEX_ATTR_NOT_RECURSIVE;
    strncpy(attr.name, "gcadapt", sizeof(attr.name));
    if (sysLwMutexCreate(&lock, &attr) != 0) {
        return;
    }
    ready = true;
    if ((err = sysModuleLoad(SYSMODULE_USB)) != 0 || (err = cellUsbdInit()) != 0) {
        note("usbd init failed", err);
        return;
    }
    in_buf = transfer_buffer(static_in, sizeof(static_in));
    out_buf = transfer_buffer(static_out, sizeof(static_out));
    note("driver registered", cellUsbdRegisterExtraLdd(&ops, VENDOR, PRODUCT));
}

void ps3_gcadapter_read(Ps3GcPad pads[PS3_GCADAPTER_PORTS])
{
    int i;

    memset(pads, 0, sizeof(*pads) * PS3_GCADAPTER_PORTS);
    if (!ready) {
        return;
    }
    lock_state();
    for (i = 0; i < PS3_GCADAPTER_PORTS; i++) {
        const unsigned char* p = &report[1 + i * PORT_SIZE];

        // The high status nibble is the pad type: 1 wired, 2 wireless, 0 none.
        if (report[0] != INPUT_REPORT || (p[0] & 0x30) == 0) {
            continue;
        }
        pads[i].connected = true;
        pads[i].buttons = p[1] | (unsigned) p[2] << 8;
        pads[i].sx = p[3];
        pads[i].sy = p[4];
        pads[i].cx = p[5];
        pads[i].cy = p[6];
        pads[i].l = p[7];
        pads[i].r = p[8];
    }
    while (events_out != events_in) {
        const char* text = events[events_out % EVENTS].text;
        int value = events[events_out++ % EVENTS].value;

        unlock_state();
        printf("gcadapter: %s (%d)\n", text, value);
        lock_state();
    }
    unlock_state();
}

void ps3_gcadapter_rumble(int port, bool on)
{
    unsigned g;

    if (!ready || port < 0 || port >= PS3_GCADAPTER_PORTS) {
        return;
    }
    lock_state();
    rumble_want = on ? rumble_want | 1u << port : rumble_want & ~(1u << port);
    g = gen;
    unlock_state();
    pump_out(g);
}

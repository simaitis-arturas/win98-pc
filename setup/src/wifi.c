/*
 * wifi.c - the Wi-Fi card's IRQ. The card's driver (W98ATH.SYS) is installed
 * like every other driver (drvplan.c, drvinst.c); what is left here is the
 * one thing only this card needs: serial ports this computer does not have
 * must not hold its IRQ.
 */
#include <windows.h>
#include "setup.h"
#include "drvinst.h"

/* legacy-detected serial ports (Enum\Root\...). Windows 98 setup "detects"
 * COM1/COM2 on laptops that have none; they keep IRQ 3/4, and PCI devices
 * routed to those IRQs (here the Wi-Fi card) get Code 12. */
#define MAX_PORTS 4
static char port_key[MAX_PORTS][300];
static int port_count;

static void detect_legacy_ports(void)
{
    HKEY root, dev;
    char id[200], inst[200], key[600], ikey[600], hw[300], cls[64];
    DWORD i, j;
    port_count = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum\\Root", 0, KEY_READ, &root) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(root, i, id, sizeof(id)) == ERROR_SUCCESS; i++) {
        path_join(key, "Enum\\Root", id);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &dev) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(dev, j, inst, sizeof(inst)) == ERROR_SUCCESS && port_count < MAX_PORTS; j++) {
            path_join(ikey, key, inst);
            reg_get(HKEY_LOCAL_MACHINE, ikey, "HardwareID", hw, sizeof(hw));
            reg_get(HKEY_LOCAL_MACHINE, ikey, "Class", cls, sizeof(cls));
            if (!(has_text_ci(hw, "PNP0500") || has_text_ci(hw, "PNP0501") ||
                  (lstrcmpiA(cls, "Ports") == 0 && has_text_ci(id, "PNP050"))))
                continue;
            /* without "Enum\": the key as device_remove() takes it */
            lstrcpynA(port_key[port_count++], ikey + 5, sizeof(port_key[0]));
        }
        RegCloseKey(dev);
    }
    RegCloseKey(root);
}

/* With the Wi-Fi driver: those ports are removed as Device Manager's Remove
 * does, and Windows gives the card its IRQ at the restart. */
void wifi_free_irq(void)
{
    int i;
    detect_legacy_ports();
    if (!port_count)
        return;
    progress_step("Freeing IRQs (removing serial ports this computer does not have)...");
    for (i = 0; i < port_count; i++)
        device_remove(port_key[i]);
    need_reboot = 1;
}

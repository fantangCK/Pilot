/* FX30 6.01: bounded runtime-PM transaction. Based on Pilot by Himpq and
 * contributors (https://github.com/Himpq/Pilot). This file deliberately stops
 * before Type-C role changes: no private ioctl or guessed ObjMsg is used. */
#pragma once

#if !PILOT_USBSSD_LAN_RO
static const char *pm_txn_label(int rc);
#endif

typedef struct UsbPmTxn UsbPmTxn;
static int pm_txn_restore(UsbPmTxn *t);

typedef struct UsbPmTxn {
    enum usbssd_control parent,controller;
    int changed_parent,changed_controller,active_parent,active_controller;
} UsbPmTxn;

static int pm_control_valid(enum usbssd_control c)
{
    return c==USB_CTRL_AUTO || c==USB_CTRL_ON;
}

static int pm_txn_begin(UsbPmTxn *t)
{
    if (!t) return -EINVAL;
    memset(t,0,sizeof *t);
    t->parent=USB_CTRL_UNKNOWN; t->controller=USB_CTRL_UNKNOWN;
    (void)usbssd_pm("",&t->parent);
    (void)usbssd_pm("/f10c0000.usb",&t->controller);
    if (!pm_control_valid(t->parent) || !pm_control_valid(t->controller)) return -EIO;
    /* Parent first, then DWC3. Never change Type-C or extcon here. */
    if (t->parent!=USB_CTRL_ON && !usbssd_pm_write("","on")) return -EIO;
    t->changed_parent=t->parent!=USB_CTRL_ON;
    if (t->controller!=USB_CTRL_ON && !usbssd_pm_write("/f10c0000.usb","on")) {
        if (t->changed_parent) (void)usbssd_pm_write("",t->parent==USB_CTRL_AUTO?"auto":"on");
        return -EIO;
    }
    t->changed_controller=t->controller!=USB_CTRL_ON;
    enum usbssd_control pc=USB_CTRL_UNKNOWN,cc=USB_CTRL_UNKNOWN;
    enum usbssd_pm_state p=usbssd_pm("",&pc),c=usbssd_pm("/f10c0000.usb",&cc);
    t->active_parent=p==USB_PM_ACTIVE; t->active_controller=c==USB_PM_ACTIVE;
    if (!t->active_parent || !t->active_controller) {
        (void)pm_txn_restore(t);
        return -EAGAIN;
    }
    return 0;
}

static int pm_txn_restore(UsbPmTxn *t)
{
    if (!t || !pm_control_valid(t->parent) || !pm_control_valid(t->controller)) return -EINVAL;
    int ok=1;
    /* Controller first, then parent, matching the reverse dependency order. */
    if (t->changed_controller && !usbssd_pm_write("/f10c0000.usb",t->controller==USB_CTRL_AUTO?"auto":"on")) ok=0;
    if (t->changed_parent && !usbssd_pm_write("",t->parent==USB_CTRL_AUTO?"auto":"on")) ok=0;
    enum usbssd_control p=USB_CTRL_UNKNOWN,c=USB_CTRL_UNKNOWN;
    (void)usbssd_pm("",&p); (void)usbssd_pm("/f10c0000.usb",&c);
    if (p!=t->parent || c!=t->controller) ok=0;
    return ok ? 0 : -EIO;
}

#if !PILOT_USBSSD_LAN_RO
static const char *pm_txn_label(int rc)
{
    return rc==0 ? "PM A/A; role unchanged" : rc==-EAGAIN ? "PM wake incomplete" : "PM wake failed";
}

static const char *usbssd_pm_lab_click(void)
{
    UsbPmTxn t;
    int rc=pm_txn_begin(&t);
    if (rc) { (void)pm_txn_restore(&t); return pm_txn_label(rc); }
    rc=pm_txn_restore(&t);
    return pm_txn_label(rc);
}
#endif



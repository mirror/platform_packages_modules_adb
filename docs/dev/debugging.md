# ADB Debugging page

## Address sanitizer

### Host

Build and run `adb_asan` target which is built with clang's address sanitizer.

### Device

Use HWASan (Hardware-assisted AddressSanitizer). This is done via `lunch`
via a `hwasan` suffixed target (e.g.: `lunch coral_hwasan-userdebug`).

## Logs

### Host

Enable logs and cycle the server.

```
$ export ADB_TRACE=all
$ adb server nodaemon
```

The environment variable `ADB_TRACE` is also checked by the adb client.

### Host libusb
Libusb log level can be increased via environment variable `LIBUSB_DEBUG=4` (and restart the server).

### Device

Set the log mask and cycle `adbd`.

```
$ adb shell su 0 setprop persist.adb.trace_mask 1
$ adb shell su 0 pkill adbd
```

`adbd` will writes logs in `/data/adb`.




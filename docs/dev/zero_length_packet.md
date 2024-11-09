# How ADB uses USB Zero-Length Packets (ZLP)

## TLDR;
There is no USB mechanism that lets a sender announce the size of a Transfer. This is not
a problem when the host side receives packet since is leverage the aprotocol. However, traffic towards the 
device must include zero length packets to mark the boundaries since the device does not leverage the aprotocol.

## Introduction

There is an asymmetry in how ADB communicates over USB. While all USB backends on the host side (Linux,
Windows, Mac, and libusb) send ZLPs, the device side never does. Why is that? This document explains
what ZLPs are, how ADB uses them, and why things are designed this way.

## USB Transfer 101

In the context of ADB, USB can be thought of as two unidirectional pipes per device.
One pipe takes care of upload while the other takes care of the download. At the end
of a pipe is a receiving buffer called the `Endpoint`.

```
  ┌──────────┐                         ┌──────────┐
  │USB Host  │                         │USB Device│
  ├──────────┤                         ├──────────┤
  │          │                         │          │
  │Endpoint◄─┼─────────────────────────┼─  Pipe   │
  │          │                         │          │
  │  Pipe ───┼─────────────────────────► Endpoint │
  └──────────┘                         └──────────┘
```

In USB parlance, sending a buffer of data on a pipe and receiving it on the other end is called a `Transfer`. On the sender side,
the USB Controller is presented with a [buffer,size] pair (this doc uses the name Linux
gives to these buffers, `URB`, but these are called "I/O request packets" (IRP) on Windows and just "buffers" on Macos). On the receiver end, the USB
Controller receives data and stores it in a URB provided by the receiver.


A URB can be very large. [Up to Linux 3.3](https://github.com/torvalds/linux/commit/19181bc50e1b8e92a7a3b3d78637c6dc5c0b5a1b),
usbfs limited the size to `MAX_USBFS_BUFFER_SIZE` (16KiB). This limit is lifted if capability `USBDEVFS_CAP_NO_PACKET_SIZE_LIM`
is detected (but then you may run into usbcore limit `/sys/module/usbcore/parameters/usbfs_memory_mb`, currently 64 MiB). This sets the maximum size of an URB to [UINT_MAX](https://github.com/torvalds/linux/blob/f1b785f4c7870c42330b35522c2514e39a1e28e7/include/linux/usb.h#L1623).
Because of the endpoint buffer size, the USB controller cannot accept that much in one go. The sender USB controller
breaks down an URB into `Packets`. There is a maximum size of packet which is called `maxPacketSize`.
This value is equal to the Endpoint buffer size at the end of the pipe.


```
       ┌────────┐                             ┌──────────┐
       │ Sender │                             │ Receiver │
       └────┬───┘                             └────┬─────┘
            │                                      │
         ┌──▼──┐                                ┌──▼──┐
         │ URB │                                │ URB │
         └──┬──┘                                └──▲──┘
     ┌──────▼───────┐                        ┌─────┴────────┐
     │USB Controller│                        │USB Controller│
     │              │                        │              │
     │     Pipe  ───┼───►─Packet──►─Packet───┼─► Endpoint   │
     └──────────────┘                        └──────────────┘
```

Note that when the USB controller
gets assigned a timeslice to send a packet, it is entirely dedicated to one pipe. This
means that it can always fill a packet up to `maxPacketSize`.


## When does a USB Transfer ends?

If URBs are broken down in Packets by the sender, how does the receiver reassemble
the Packets into the URB on the other side?

The key concept to get out of this whole document is that there is no mechanism
in USB for the sender to announce the size of a Transfer. Instead, the receiving
end uses the following rules. A Transfer is considered done when either of the following condition
is met.

- An error occurred (device disconnected, ...).
- The URB is full.
- The size of the packet is less than `maxPacketSize` (this is a Short-Packet). This is
a different behavior from the usual UNIX `read(3)` which is allowed to return less than required
without meaning that the stream is over.
- Too much data is received. The URB overflows (this is also an error).

### Example 1: The URB is full

For a USB3 bulk pipe, the `maxPacketSize` is 1024. The sender "S" wishes
to send 2048 bytes. It creates a URB, fills it with the 2048 bytes, and gives the URB
to the USB controller. On the
received side "R", the USB controller is provided with a URB of side 2048.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R URB full, Transfer OK!
```

At this point R's URB is full. R USB controller declares the Transfer over
and calls whatever callback the client provided the URB.

### Example 2: Short-Packet

Same USB3 bulk as Example 1. The `maxPacketSize` is 1024. The sender wishes
to send 2148 bytes. It creates a URB of size 2148 bytes and fills it with data.
On the received side, the USB controller is provided with a URB of size 4096.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R
S ->  100 -> R Short-Packet, Transfer OK!
```

The receiver end detects a short packet. Even though it was provided with a 4906
byte URB, it declares the Transfer completed (and records the actual size
of the Transfer in the URB).

### Example 3: Overflow

Same USB3 bulk as Example 1. The `maxPacketSize` is 1024. The sender wishes
to send 4096 bytes. It creates a URB, fills it with the 4096 bytes. On the
receiver side, the USB controller is provided with an URB of size 2148.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R
S -> 1024 -> R ERROR, Transfer failed!
```

On the third packet, the receiver runs out of space in the URB (it only had 100
bytes available in the URB). Without a way to fully store this packet,
it discards everything and returns an error stating that the Transfer was not successful.

## Preventing overflow and the need for Zero-Length Packets.

There are two techniques to avoid overflows.

### Using a protocol
One technique is to create a protocol on top of Transfers.
ADB does that with its "aprotocol" ([protocol.md](protocol.md)).

In aprotocol, the sender creates a Transfer containing a header which is
always 24 bytes. Then it sends a separate Transfer containing the payload.
The size of the payload is in the header. This way the receiver always knows
what size of URB to provide to the USB controller: it first requests a 24 byte URB
read, extracts the size of the payload, then issues a second URB read request
with the extracted size of the payload.

### Using a multiple of `maxPacketSize`

The other technique to avoid overflows is for the receiver to always use a URB with
a size which is a multiple of the `maxPacketSize`. This way a Transfer always ends properly.
* A max size packet will exactly finish to fill the URB, ending the Transfer.
* A short packet will end the Transfer.

This technique comes with an edge case. Take the example of a USB3 pipe where
`maxPacketSize` is 1024. The sender wishes to send 3072 byte. It creates a URB
of that size, fills in the data and gives it to the USB controller which breaks
it into Packets. The receiver decides to read with a URB of size 4096.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R
S -> 1024 -> R
.
.
.
Stalled!
```

After the USB controller on the sender side has sent all the data in the URB, it won't send anything else.
But none of the ending conditions of a Transfer have been reached on the receiving end. No overflow, no short-packet, and the URB is not
full (there is still 1024 bytes unused). As is, the USB controller on the receiving end will never declare the Transfer
either successful or failed. This is a stall (at least until another Packet is sent, if ever).

This condition is entered when the size of a URB to send is a multiple of `maxPacketSize`
but less than the size of the URB provided by the receiving end. To fix this condition,
the sender MUST issue a Zero-Length Packet. Technically, this is a short packet (it is less
than `maxPacketSize`). Upon receiving the ZLP, the receiver declares the Transfer
finished.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R
S -> 1024 -> R
S ->    0 -> R Short-Packet, Transfer is over!
```

## Implementation choices

By now, it should be clear that whether a sender needs to send a ZLP depends on the way
the receiver end of a USB pipe works.

### ADB Device to Host pipe communication design

The receiver on the host leverages ADB aprotocol ([protocol.md](protocol.md)). It
first creates a URB of size 24 bytes to receive the header. Then it creates a URB
Transfer
of the size of the payload. Because the URBs are always exactly the size of the Transfer
the device sends, there is no need for LZP. The USB Controller on the host side will always be able
to declare a Transfer complete when the URB is full and there will never be any overflow.

The drawback of this technique is that it can consume a lot of RAM because multiple
URBs can be in flight at a time. With the maximum size of
a apacket payload being MAX_PAYLOAD (1MiB), things can quickly add up.


### ADB Host to Device pipe communication design

On the device side, the receiver does not leverage the ADB aprotocol ([protocol.md](protocol.md)).
I suspect this was done to reduce memory consumption (the first Android device had a total RAM size of 192MiB).

The UsbFS connection always requests the same
Transfer size. To prevent overflows, the size is picked to be a multiple of the `maxPacketSize` (1x would be
valid but the overhead would will performances). Currently, the value is kUsbReadSize (16384). USB endpoints
have a well known `maxPacketSize` so 16384 works for all of them (this list is for bulk transfers only which
ADB exclusively uses).

* Full Speed: 8, 16, 32, or 64 bytes.
* High Speed: 512 bytes.
* Super Speed: 1024 bytes.

When the apacket payload size is a multiple
of the `maxPacketSize`, the sender on the host side MUST send a ZLP to avoid stalling
on the receiver end.


## What happens if the host sender has a bug and ZLPs are not sent?

If there is a bug on the host and ZLPs are not sent, several things can happen.
You can observe normal behavior, stalled communication, or even device disconnection.

Because there are many buffers before the USB controller layer
is hit, the issue won't be deterministic. However my experience showed that attempting to
push 10GiB  rarely
fails to bring up instabilities.

```
$ dd if=/dev/urandom of=r.bin bs=1G count=10 iflag=fullblock`
$ adb push -Z r.bin /datal/local/tmp
```

### 1. Nothing breaks

You could be unlucky and not trigger the fault.

### 2. Stall

A payload of a size that's a multiple of `maxPacketSize` but of size less than kUsbReadSize (16384) is sent.
This is a stall as previously described.

### 3. Disconnection (due to merged packets)

In real-life usage, there is rarely a single thing happening on ADB. Users often also run logcat, Studio
monitors metrics, or perhaps the user has a shell opened. What happens if a connection goes stalls
but then something else sends an apacket?

The first Transfer of the apacket will be an apacket header which is 24 bytes. This will be considered
a short-packet. The previous stalled Transfer will be completed with the header appended. This will
confuse UsbFS since the payload will be 24 bytes more than it should be. In this condition, the connection
is closed. The log message is

```
"received too many bytes while waiting for payload"
```

or

```
received packet of unexpected length while reading header
```

A summary inspection of logs may make it look like a payload Transfer
was merged with the next header Transfer.
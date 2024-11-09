# How ADB uses USB Zero-Length Packets (ZLP)

## Introduction

There is an asymmetry in how ADB communicates over USB. While all USB backends on the host side (Linux, Win,
Mac, and libusb) send ZLPs, the device side never does. Why is that? This document explains
what are ZLPs, how ADB uses them, and why things are designed this way.

## USB Transfer 101

In the context of ADB, USB can be thought of as two unidirectional pipes per device.
One pipe takes care of upload while the other takes care of the download. At the end
of a pipe is a receiving buffer called `Endpoint`.

```
  ┌──────────┐                         ┌──────────┐
  │USB Host  │                         │USB Device│
  ├──────────┤                         ├──────────┤
  │          │                         │          │
  │Endpoint◄─┼─────────────────────────┼─Pipe     │
  │          │                         │          │
  │  Pipe ───┼─────────────────────────► Endpoint │
  └──────────┘                         └──────────┘
```

In USB parlance, sending a buffer of data on a pipe and receiving it on the other end is called a `Transfer`. On the sender side,
the USB Controller is presented with a [buffer,size] (this doc uses the name Linux
gives to these buffers, `URB`, but these are called "I/O request packet" (IRP) on Windows and just "buffer" on Macos). On the receiver end, the USB
Controller receives data and stores it in a URB provided by the receiver.


A URB can be very large. The max size used to be 16KiB on Linux but now it is several
MiBs. The USB cannot accept that much in one go. The sender USB controller
breaks down an URB into `Packets`. There is a maximum side of packet which is called `maxPacketSize`.
This value comes from the size of the Endpoint buffer at the end of the pipe.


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
gets assigned a timeslice to send a packet, it is entirely dedicated to a pipe. This
means that it can always fill a packet up to `maxPacketSize`.


## When does a USB Transfer ends?

If URBs are broken down in Packets by the sender, how does the receiver re-assembles
the Packets into the URB on the other side?

The key concept to get out of this whole document is that there is no mechanism
in USB for the sender to announce the size of a Transfer. Instead the receiving
end uses rules. A Transfer is considered done when either of the following condition
is met.

- An error occurred (device disconnected, ...).
- The URB is full.
- The size of the packet is less than `maxPacketSize` (this is a Short-Packet).
- Too much data is received. The URB overflows (this is also an error).

### Example 1: The URB is full

With the pipe being USB3 bulk, the `maxPacketSize` is 1024. The sender "S" wishes
to send 2048 bytes. It creates a URB, fills it with the 2048 bytes, and gives the URB
to the USB controller. On the
received side "R", the USB controller is provided with an URB of side 2048.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R URB full, Transfer OK!
```

At this point R's URB is full. R USB controller declares the Transfer over
and callback whatever client provided the URB.

### Example 2: Short-Packet

Same USB3 bulk as Example 1. The `maxPacketSize` is 1024. The sender wishes
to send 2148 bytes. It creates a URB of size 2148 bytes and fills it with data.
On the received side, the USB controller is provided with an URB of side 4096.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R
S ->  100 -> R Short-Packet, Transfer OK!
```

The receiver end detects a short packet. Even though it was provided a 4906
bytes URB, it declares the Transfer completed (and records the actual size
of the Transfer in the URB).

### Example 3: Overflow

Same USB3 bulk as Example 1. The `maxPacketSize` is 1024. The sender wishes
to send 4096 bytes. It creates a URB, fills it with the 4096 bytes. On the
received side, the USB controller is provided with an URB of side 2148.

```
Traffic:
S -> 1024 -> R
S -> 1024 -> R
S -> 1024 -> R ERROR, Transfer failed!
```

On the third packet, the receiver runs out of space in the URB (it only had 100
bytes available in the URB). Without a way to fully store this packet,
it discards everything and returns an error stating that the Transfer was not successful.

## Preventing overflow and the needs for Zero-Length Packets.

There are two techniques to avoid overflows.

### Using a protocol
One technique is to create a protocol on top of Transfers.
ADB does that with its "aprotocol" ([protocol.md](protocol.md)).

In aprotocol, the sender creates a Transfer containing a header which is
always 24 bytes. Then it sends a Transfer containing the payload.
The size of the payload is in the header. This way the receiver always know
what size of URB to provide to the USB controller: It first requests a 24 bytes URB
read, extract the size of the payload, then issue a second URB read request
with the expected size of the payload.

### Using a multiple of `maxPacketSize`

The other technique to avoid overflows is for the receiver to always use a URB with
a size which is a multiple of the `maxPacketSize`. This way a Transfer always ends properly.
* A max size packet will exactly finish to fill the URB, ending the Transfer.
* A short packet will end the Transfer.

This technique comes with an edge case. Take the example of a USB3 pipe where
`maxPacketSize` is 1024. The sender wishes to send 3072 bytes. It creates an URB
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
But none of the ending condition of a Transfer have been reached on the receiving end. No overflow, no short-packet, and the URB is not
full (there is still 1024KiB unused in the URB). As is, the USB controller on the receiving end will never declare the Transfer
either succesfull or fail. This is a stall (at least until another Packet is sent, if ever).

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

The UsbFS connection always request the same
Transfer size. To prevent overflows, the size is picked to be a multiple of the `maxPacketSize`.
Currently the value is kUsbReadSize (16384). USB endpoints have well known `maxPacketSize` so 16384 works
for all of them (this list is for bulk transfers only which ADB exclusively uses).

* Full Speed: 8, 16, 32, or 64 bytes.
* High Speed: 512 bytes.
* Super Speed: 1024 bytes.

When the apacket payload size is a multiple
of the `maxPacketSize`, the sender on the host side MUST send a ZLP to avoid stalling
on the receiver end.


## What happens if the host sender has a bug and ZLPs are not sent?

If there is a bug on the host and LZPs are not sent, several things can happen,
You can observe normal behavior, stall communication, or even device disconnection.

Because there are many buffers before the USB controller
is hit, the issue won't be deterministic. However my experience showed that attempting to
push 10GiB (`dd if=/dev/urandom of=sample.bin bs=1G count=10 iflag=fullblock`) rarely
fails to bring up instabilities.

### Nothing breaks

You could be unlucky and not trigger the fault. As we will see in the examples next, the error
condition is peculiar.

### Stall

A payload of size multiple of `maxPacketSize` but of size less than kUsbReadSize (16384) is sent.
This is a stall as previously described. If this happens during an `adb push` or `adb install`, the progressing
percentage stops increasing. The device looks frozen.

### Merged packets

In real-life usage, there is rarely a single thing happening on ADB. Users often also run logcat, Studio
monitors metrics, or perhaps the user has a shell opened. What happens if a connection goes stall
but then something else send an apacket?

The first Transfer of the apacket will be apacket header which is 24 bytes. This will be considered
a short-packet. The previous stalled Transfer will be completed with the header appended. This will
confuse UsbFS since the payload
will be 24 bytes more than it should. In this condition, the connection is closed. The log message is

```
"received too many bytes while waiting for payload"
```

or

```
received packet of unexpected length while reading header
```

This error is called merged packet because a summary inspection of logs may make it look like a payload Transfer
was merged with the next header Transfer.
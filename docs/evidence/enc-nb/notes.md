# C-06 and C-17: what the public 7.1 text says, and what was run

Source: QNX SDP 7.1 PPS Developer's Guide, fetched 2026-12-12 (pages show "Page updated: March 12, 2026").
No real QNX 7.1 PPS was available. Nothing here is compared with one.

## Quotations

**Q1** (`topic/objects_attribute_syntax.html`, "Attribute syntax")

> Attribute lines in a PPS object file are of the form attrname:encoding:value\n ... The end of the attribute name and the end of the encoding are marked by colons (":"). Subsequent colons are ignored.
> PPS doesn't interpret the encoding; it simply passes the encoding through from publisher to subscriber. Thus, publishers and subscribers are free to define their own encodings to meet their needs.
> :b64: Base64 encoding; :json: JavaScript Object Notation encoding
> An attribute's value can be any sequence of characters, except: a null ("\0" in C, or hexadecimal 0x00), a linefeed character ("\n" in C, or hexadecimal 0x0A)

**Q2** (`topic/options_pathname_openoptions.html`, option `wait`)

> Open the file with the O_NONBLOCK flag cleared so that read() calls wait until the object changes or a delta appears.

**Q3** (`topic/publishing.html`) "This operation is nonblocking" (write).

The page that describes plain-open read behaviour in the "Subscribing" chapter was not found by URL in this session; Q2 is the explicit statement
(`?wait` clears O_NONBLOCK, so a plain open keeps it). That a non-blocking read with nothing new returns 0 bytes (not EAGAIN) stays Stele's reading (D-09, Q-04).

## Reading taken

- C-06: the service must not validate or normalise `:json:` and `:b64:` values. Invalid JSON or base64 is stored and returned byte for byte. The core already did this; no core change was made. Adding validation would contradict Q1.
- Known deviation that stays: Stele accepts only 16 lowercase letters or digits as an encoding token (D-07). Q1 says publishers may define any encoding.

## Runs

- Host: tests/unit/test_enc.c (T-UNIT-014, T-UNIT-015), 2 of 2 ([host-test_enc.tap](host-test_enc.tap)); full `make test`: [host-make-test.log](host-make-test.log).
- Guest (QNX 8.0.0 x86pc, QEMU TCG, image built outside the repo, QEMU stopped afterwards): tests/conformance/run.sh, 87 of 87, 0 fail, 0 skip, including T-OBJ-014 and T-RD-006 ([../target/conformance-enc-nb.tap](../target/conformance-enc-nb.tap)).
- Negative control, same guest: the T-RD-006 script run against `n1?wait` instead of a plain open: the first read returns the object, the second blocks for 1501 ms and ends with `err=EINTR` (the probe's 1500 ms timeout). A blocking plain open would therefore fail T-RD-006.

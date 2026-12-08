# `?opens` / `_opens` / `%@name.r,w`: what the public 7.1 documentation says

Source of every quotation: the QNX SDP 7.1 PPS Developer's Guide on qnx.com,
fetched 2026-12-08 (pages show "Page updated: March 12, 2026"). The quotations
are short excerpts. All 48 pages under
`https://www.qnx.com/developers/docs/7.1/com.qnx.doc.pps.developer/topic/`
reachable from `about.html` were read; a search for `opens` and `_opens` finds
the option only on the page in Q1 (other hits are the English verb).

No real QNX 7.1 PPS was available. Nothing here is verified against one.

## Quotations

**Q1** (`options_pathname_openoptions.html`, option `opens`)

> Update an _opens::rd,wr attribute when the open count changes.
> This option lets you receive notifications about the number of file descriptors opened for an object for writing and reading.
> A notification is generated in following format: `%@objname.read_count,write_count`
> Notifications are sent each time that the number of readers or writers changes.
> These numbers increase each time that open() is called, and decrease when close() is called.
> O_RDONLY increases the number of readers, O_WRONLY the number of writers, and O_RDWR the number of readers and writers.
> For example, if you use the following code to create a PPS object: `fd = open("/pps/test_obj?opens", O_CREAT|O_RDWR, 0666);`
> then after reading from this file descriptor, the following notification is received: `%@test_obj.1,1`
> If you open the same PPS object with O_WRONLY, then the following notification is generated: `%@test_obj.1,2`

**Q2** (`options_pathname_openoptions.html`, intro)

> the PPS service uses any data that follows a question mark in a pathname to apply open options on the file descriptor used to access the object.

**Q3** (`options_pathname_openoptions.html`, option `delta`, `wait`)

> delta: Open the object in delta mode.
> wait: Open the file with the O_NONBLOCK flag cleared so that read() calls wait until the object changes or a delta appears.

**Q4** (`objects_chg_notification_.html`)

> when an object is deleted, PPS sends a single -@objectname to any application that has that object open.
> ... it places a notification string into the queue of any subscriber or publisher that has open either that object or the .all special object for the directory with the modified object.

(The second sentence is about create, delete and truncate. It does not mention `%@`.)

**Q5** (`objects_objectfiles.html`, Attribute order)

> PPS doesn't guarantee that attributes will be read in the same order that they were written to the object.

**Q6** (`persistence.html` family, `options_non_persist_qualifier.html`)

The pages describe persistence of attributes and the `nopersist` option and
qualifier. None mentions `_opens`.

**Q7** (`subscription_delta.html`)

> a subscriber's first read in delta mode returns all attributes for an object, while subsequent reads return only the changes since that subscriber's previous read.

**Q8** (`subscribe_multiple_all.html`)

> A read in full mode will return at most one object per read.

## Classification

EXPLICIT: the text above states it. INTERPRETATION: the text is silent or
ambiguous; Stele's choice is listed with the reason. Numbering matches
DECISIONS D-99.

| # | Behaviour | Class | Basis |
|---|---|---|---|
| 1 | `_opens::<r>,<w>` is the attribute; readers first, then writers | EXPLICIT | Q1 `_opens::rd,wr` |
| 2 | Notification line is `%@<name>.<readers>,<writers>` | EXPLICIT | Q1 |
| 3 | Counts rise on `open()` and fall on `close()`; a notification each time they change | EXPLICIT | Q1 |
| 4 | `O_RDONLY` is a reader, `O_WRONLY` a writer, `O_RDWR` both | EXPLICIT | Q1 |
| 5 | A descriptor counts itself (one `O_RDWR` open gives `1,1`) | EXPLICIT | Q1 example |
| 6 | The opener with `?opens` receives `%@name.1,1` when it reads, after its own open | EXPLICIT | Q1 example |
| 7 | A descriptor opened without `?opens` counts, and its open notifies the `?opens` descriptor (`1,2`) | EXPLICIT | Q1 example (second open has no option) |
| 8 | One `O_RDWR` open is one notification, not one per side | EXPLICIT (by the example: one line `1,1`) | Q1 |
| 9 | After deletion the application gets a single `-@name` | EXPLICIT | Q4 |
| 10 | The `opens` option takes no value; `opens=1` is `EINVAL` | INTERPRETATION | Q1 lists it with no value, others (`wait`) likewise; the text does not say a value is an error |
| 11 | Only descriptors opened with `?opens` receive `%@` lines | INTERPRETATION | Q1 "This option lets you receive notifications" suggests it, never says others do not |
| 12 | `%@` is a separate read result, before the object text; the opener's first read returns the line, the next read the object | INTERPRETATION | Q1 says "after reading", not what else the read returns. Q7/Q8 say the first read returns the object |
| 13 | The opener's line shows the counts at the time of its first read, not at its open | INTERPRETATION | not addressed |
| 14 | If the object changed counts before the opener's first full read, the queued `%@` lines are dropped in favour of the full object, which carries the current `_opens` | INTERPRETATION | not addressed; the counts are not lost |
| 15 | `_opens` appears in the full read of every descriptor of the object (not only `?opens` ones), while at least one descriptor was opened with `?opens`; none otherwise | INTERPRETATION | Q1 says "an _opens attribute" of the object, not whose view |
| 16 | `_opens` is the last line of the object | INTERPRETATION | Q5 allows any order |
| 17 | `_opens` in delta blocks, events, journal, snapshots: never | INTERPRETATION | not addressed; counts change on open and close, which are not writes |
| 18 | `_opens` is read-only: writing or deleting it gives `EPERM` | INTERPRETATION | not addressed |
| 19 | `_opens` is never persisted and is gone after a restart | INTERPRETATION | Q6 silent; it describes live descriptors |
| 20 | A count change does not change the object version, so it does not wake a plain reader or reach `.all` | INTERPRETATION | Q4's list is create, delete, truncate; not `%@` |
| 21 | `.all`, `.notify` and directory descriptors are not counted and get no `%@` | INTERPRETATION | Q1 speaks of "an object" |
| 22 | `?wait` readers wake on a `%@` line, as for a delta | INTERPRETATION | Q3: "until the object changes or a delta appears"; a notification line is closest to the second |
| 23 | `?delta` descriptors get `%@` lines in their queue, in order with delta blocks | INTERPRETATION | Q1 gives no mode restriction |
| 24 | After the object is deleted no `%@` line is sent | INTERPRETATION | Q4 "single -@"; the text does not say count changes stop |
| 25 | On close of the last `?opens` descriptor, `_opens` vanishes from reads | INTERPRETATION | not addressed |
| 26 | A duplicated descriptor is one open (the count follows `open()` and the final `close()` of the open file, not `dup()`) | INTERPRETATION | Q1 names `open()` and `close()` only |
| 27 | Directory open of `.all` by `?opens` has no effect | INTERPRETATION | not addressed |

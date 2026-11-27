# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

dltools is a set of command line utilities for Blackmagic Decklink cards, written in
C++ against the Decklink SDK. The primary tool is `dlplay`, which decodes a video
file or network stream and plays it out of the card as an SDI source. Also included:
`dlcap` (capture raw YUV from SDI), `dlcard` (play a static test card, currently
75% colour bars in 8-bit UYVY, default 720p59.94), `dlsync` (end-to-end latency and
lipsync through an external chain), `dlinfo` (enumerate cards and
supported modes) and `dlskel` (template for new tools).

`dlcard` draws every combination of its two static overlays (`-o` centre text, which
defaults to the card's model name, and `-m` video mode) into its own background buffer
up front. Each output frame is a copy of the current background into the next frame of
a fixed ring of `PREROLL_FRAMES+2`, plus, with `-t`, the timecode for that frame number
blitted from prerendered glyphs and set in the SDI metadata (RP188, or VITC for SD). The
ring is safe to reuse because a frame is only scheduled after a completion, and it is
even so each frame is always odd or always even, which keeps the VITC1/VITC2 choice at
high frame rates from leaving a stale timecode on a reused frame. The `o`/`m`/`t` keys
change what the next frame gets, so a toggle appears after the preroll depth.
Timecode is drop frame at 29.97 and 59.94 (flag on every frame, `;` on screen); 23.98
has no drop frame form and counts non-drop.

`-a` adds a middle C tone at -20 dBFS on every audio channel. Like the timecode it is computed from its
sample number, so a partial `ScheduleAudioSamples` write needs no leftover buffer: the next
block starts from the first sample not written. It is scheduled with a timescale of 48000
and the sample number as the stream time, the one exception to the 180kHz convention,
because a sample is 3.75 ticks of 180kHz. It is kept 250ms ahead of playback, which also
bounds the latency of muting with `a`, and once `-n` has requested the stop it is only
topped up to the end of the last frame, since the buffer level cannot be read after
playback has stopped.

`dlsync` is a copy of `dlcard`'s output (bars, burnt-in and RP188/VITC timecode, tone)
with an `IDeckLinkInput` on the same card, so it needs a full duplex card (`dlinfo` reports
the duplex mode). Each received frame's timecode is turned back into the frame number it
was sent as (`timecode_to_frame`, the inverse of `frame_to_timecode`, unwrapped to the
nearest day), whose send time is its number times the frame duration in output stream
time. At high frame rates a frame carrying VITC2 rather than VITC1 is the odd one of its
pair. In SD the timecode is sent as VITC and, where the card can (the 4K models), as RP188
too, and read back as whichever arrives, VITC first: the enc->dec chain tested passes only
the RP188 (ancillary timecode) in 576i and drops VITC. A change of display mode in the chain wakes the main loop, which stops and exits
with an error. Capture passthrough is disabled so the output never follows the input.

The latency is the frame's `GetHardwareReferenceTimestamp` less its send time. On the 4K
Extreme 12G the frame timestamps are on the **input's** hardware reference clock, whose
base differs from the output's by days, so the output stream time is related to the input
clock, not the output clock, by reading input clock, stream time, input clock and taking
the midpoint. The stream time drifts about 46 ppm against that clock, so the main loop
publishes the tightest sample of each second to the callback rather than measuring once.

The picture (bars or black) and the tone are on for `CYCLE_SECONDS` (10) s of frames (`10*fps`, so 10.01 s
at 59.94) and off for the same, `frame_is_on()`. The tone's gain is a pure function of the
sample number, `tone_gain()`: a 5 ms linear ramp centred on the exact time of the first frame
of each run, which falls between samples at 59.94. Received audio samples are timed on the
input's clock through the stream time of the video frame they came with. The level is the
rectified mean over one tone period, not RMS, because RMS over a linear ramp crosses 50%
about 0.23 ms early on the rise and late on the fall; the residual error is ±0.2 ms,
depending on the tone's phase at the edge. The threshold is half the measured on level, not
the nominal -20 dBFS, so a chain which changes the level still measures correctly. An audio
edge is numbered by the video latency and matched to the arrival of the frame whose
timecode is that edge. Lipsync is audio minus video, positive when the audio is late. The
mean luma of each frame is only a check against its timecode.

`--calibrate`, run on a loopback cable, saves the mean latency and lipsync as the card's own
to `~/.dlsync` (or `-f`), one line per mode keyed by `describe_display_mode`, e.g.
`720p5994 video 16.661 lipsync 0.123`, and normal runs subtract them. Lipsync needs the off
edge at 10 s and the on edge at 20 s; a calibration stopped before any edge keeps the
lipsync saved before.

At startup `IDeckLinkStatus` gives the mode the card is still sending from its last use
and the mode detected on its input. If both are the mode about to be sent, the chain is
already in it and measurement starts at once. Otherwise the chain has to change mode,
which restarts it: it can take tens of seconds, drop its signal several times and hold a
false steady latency for several seconds on the way. So until it has settled, a change of
mode is waited for rather than fatal, nothing is measured, and the status line says what
is being waited for. It has settled once the latency has stayed within half a frame for
`SETTLE_SECONDS` (10). After that a mode change is fatal. The lipsync of the encoder and
decoder tested is different after each restart but steady within a run to 0.15 ms, while
its latency returns to within 1 ms. Each stereo pair can be encoded with a different audio
codec, so pairs can differ in lipsync by tens of ms. After a mode
change the first lipsync measurement is left out (`discard_first`) as a precaution, which
delays the first result by 10 s.

Messages to the user speak of the "enc->dec chain", the "end-to-end latency" and the
"lipsync" per channel, never of edges or the picture and tone turning on or off: each
lipsync measurement is reported as one line with the latency and both channels, and the
report gives each channel's lipsync over the run. A pair of channels whose values agree to the
digits shown is written once, `[1-2: +74.60, 3-4: +74.60]`. The report puts the mean, min and
max on three lines in aligned columns, joining a pair only if it agrees in all three. The status line shows the last latency
and lipsync, then either a note (`no timecode`, `timecode not advancing`, `timecode ahead
of the output`) or `next measurement in N s`, the countdown to the next edge. Latency is
from the first arrival of a frame, so a frame whose timecode does not advance (a decoder repeating a frame) is left out and counted, as is one whose latency would
be negative, which means the chain replaced the timecode. Frames without timecode before the
first one with it are the decoder's output from before the first frame came back, and are
not reported as dropouts. The final report warns about any of these, about a picture which
disagreed with its timecode, and about a channel with no edges or a tone level more than
1 dB from -20 dBFS.

## Build

Plain Makefile, no configure step and no test suite.

```sh
make                # optimised build of all tools
make debug          # same objects, no -O2/-ffast-math/-fomit-frame-pointer
make DEBUG=1 dlplay # debug build of one tool or object
make clean
make dlplay         # build a single tool
sudo make install   # installs to $(PREFIX)/bin, default prefix /usr/local
```

The flags are chosen when the Makefile is read, not per target: optimised unless the
goals include `debug` or `DEBUG=1` is given, so `make dlconv.o` is optimised like `all`.
Release and debug write the same `.o` files, but every object depends on `.cxxflags`,
which holds the compile command and is only rewritten when it changes, so switching
recompiles everything without a `make clean`.

The Decklink SDK is expected at `/usr/local/decklink/include` (`SDKDIR` in the
Makefile); `DeckLinkAPIDispatch.cpp` is compiled out of there into the build.

The dependency list at the bottom of the Makefile is hand-pasted output from
`make depend` (which just adds `-MMD`). If you add an include, regenerate and paste
it back, or the incremental build will miss header changes.

### Feature flags

Set at the top of the Makefile, not via configure:

| Flag | Default | Effect |
|---|---|---|
| `LIBYUV` | 1 | `-DHAVE_LIBYUV`, links `-lyuv -ljpeg` |
| `FFMPEG` | 1 | `-DHAVE_FFMPEG`, links avcodec/avformat/avutil/swresample |
| `FREETYPE` | 1 | `-DHAVE_FREETYPE`, links freetype and fontconfig into `dlcard` only, for its `-d`/`-m` text |

**`FFMPEG=0` means H.264, HEVC, AV1, AAC and E-AC-3 do not decode.** Those paths become `dlexit("no
support for ... in this build")`, in both the elementary-stream and transport-stream
dispatch, so the README's claim of H.264 support only holds while ffmpeg is enabled.
MPEG-2 falls back to libmpeg2 when ffmpeg is off, and MPEG audio and AC-3 to `dlmpg123` and
`dlliba52`, so an `FFMPEG=0` build still plays MPEG-2 with those but nothing else beyond raw
YUV. The AAC and E-AC-3 stream types are left out of its list, so their pids are not chosen. The ffmpeg decoders pad each plane's rows, so their output
is converted with `frame->linesize`; an SD width such as 720 is not a multiple of the
padding, so ignoring it shears the picture.

The ffmpeg code targets the current API (verified against ffmpeg 8.0): the decoders
use `avcodec_send_packet`/`avcodec_receive_frame`, and `libavcodec/avcodec.h` must be
included explicitly in `dldecode.h` because `avformat.h` no longer pulls it in.

## Architecture

### Three-layer pipeline

Everything in `dlplay` flows through three virtual base classes, each in its own
file, wired together in `main()` in `dlplay.cpp` based on an autodetected
`filetype_t`:

```
dlsource  (dlsource.h)  transport:  dlfile / dlmmap / dlsock / dltcpsock
   |  raw bytes
dlformat  (dlformat.h)  container:  dlformat(raw) / dlestream / dltstream / dlavformat
   |  elementary stream bytes + PTS/DTS
dldecode  (dldecode.h)  codec:      dlyuv / dlmpeg2 / dlffvideo / dlffaudio / dlmpg123 / dlliba52 / dlpcm
   |  UYVY or v210 written straight into a Decklink frame buffer
IDeckLinkOutput
```

Each layer is attached to the one below with `attach()`. Adding a codec or a
container means subclassing the relevant base and adding a case to the dispatch
switch in `dlplay.cpp` (around the `switch (filetype)`).

### Source readers

`dlsource::attach()` returns another `dlsource *` — an **independent reader** on the
same data, with its own read position, EOF and error flags and read buffer. `dlfile`
implements a reader by reopening the file, one fd each; `dlmmap` shares the mapping
and gives the reader its own pointer into it; `dlsock::attach()` returns `this`, since
a socket has a single read position.

Readers belong to the source that created them and are deleted with it, so a
`dlformat` never frees the reader it holds.

`dlplay` probes with the source object itself (`find_pid_for_stream_type`, then
`source->rewind()`) before any format filter is attached, so the probe never disturbs
a reader.

File input is memory mapped (`USE_MMAP` at the top of `dlplay.cpp`, on by default);
build with it commented out to fall back to `dlfile` and ordinary `read()`.

### Transport stream demux

`dldemux` (in `dlts.cpp`) is the only thing that reads a transport stream. It holds
one reader and, on demand, pulls 188-byte packets and assembles whole PES packets into
a queue **per pid**; packets for pids nobody registered are discarded. Each
`dltstream` format filter is a consumer of one pid: `dltstream::read()` pops the next
PES packet, and if that pid's queue is empty the demux reads more input, queueing the
other pids' packets as it goes. Reading is pull-driven, single threaded, no read-ahead
thread.

This is what lets the video and audio filters be far apart in the file but together in
time from a single read position, which in turn means a transport stream works from a
socket, not just a seekable file. One `dldemux` is created in the `TS` case in
`dlplay.cpp` and shared by both filters; `dltstream::attach(dlsource *)` makes a
private demux for a single pid, for callers outside `dlplay`.

A queue holds only the skew between the pids, which is well under a second in a sane
mux, but at high bitrates that is still a lot of bytes. `MAX_QUEUE_BYTES` (32MB)
caps it: past that, the oldest packets for that pid are dropped with one warning, which
means a consumer has stopped reading or the mux is badly skewed.

`find_pid_for_stream_type`, also in `dlts.cpp`, is what chooses the pids: it reads the
PAT and PMT and returns the first pid carrying one of a list of stream types, along
with the type it found, which is how `dlplay` picks a decoder. Stream type 0x06 is
private data and does not name a codec, so the descriptors of that elementary stream
are consulted: a DVB AC-3 descriptor or an `AC-3` registration reports 0x81 (so DVB
AC-3 audio reaches the AC-3 decoder, not `dlpcm`), the DVB enhanced AC-3 and AAC
descriptors report 0x87 and 0x11, a `BSSD` registration reports 302M, and a
codec with no decoder here reports a stream type which is not in the list, so the pid
is skipped and the search goes on. Private data with nothing to identify it is still
assumed to be SMPTE 302M.

### Looping

For elementary streams, looping is in `dlformat::read()`, which rewinds its own reader
and re-reads when a read comes up short.

Raw YUV can instead loop over a range of frames, given with `-a` and `-n`: `dlyuv` counts
the frames it has read and seeks its format back to the first one (`dlformat::seek()`,
which only `dlfile` and `dlmmap` implement). `-a` and `-n` are rejected for any other input.

Every input loops forever unless `-c` gives the number of passes. Passes are counted where
the input loops: `dlformat::loop()` for the formats, `dldemux::fill()` for a transport
stream (so its pids end together), and `dlyuv` itself for a range of frames. After the last
pass a read returns nothing and `finished()` is true, on the format and on the decoder.
`dlffvideo` then drains the pictures its parser and decoder still hold. `dlplay` then stops
decoding and waits for every scheduled frame but the one on screen to complete, starting the
playback first if the input ended during the preroll.

For transport streams the demux loops the input itself: at end of input it rewinds the
one reader and carries on, so every pid loops at the same point. The last PES packet of
each pid is only ended by the end of the input, so it is queued first, or the last picture of every pass is lost. Because the scheduler in `dlplay` needs monotonic timestamps (and
exits on any that go backwards — see the loop debugging block in the playout loop),
`dldemux::rebase_timestamp()` adds an offset to every PTS and DTS so that a new pass
through the input continues from the highest timestamp of the previous pass, which may be
an audio one a little past the end of the video, so the video can hold for a few frames at the loop. The
offset is common to all pids, so their relative timing is unchanged across the loop.

The data either side of a loop is not continuous, and a decoder which is holding part
of a frame will otherwise join the two and emit a frame with the wrong timestamp. So
the first PES packet of each pid in a new pass is marked, `dlformat::discontinuity()`
reports it for the packet just read, and a decoder throws away what it has buffered:
`dlffvideo` first gives out the pictures its frame threads still hold (about 19 for 4K HEVC,
lost if it just flushed) and then re-initialises its parser and flushes the codec, `dlffaudio` drains its
parser into the decoder and re-initialises it (the parser holds the last frame of a pass
until told no more data follows; the decoder and resampler carry on, as audio frames
reference nothing), `dlmpg123` re-opens its
feed, `dlliba52` drops the part of an AC-3 frame it holds and syncs again, and `dlpcm`
drops a partly filled AES3 packet and starts the next one. `dlmpeg2`, which is only used when
the ffmpeg decoders are compiled out, does not do this yet.

### Decoder probing

`dldecode::attach()` **consumes input** — decoders parse forward looking for a
sequence/parameter-set header and fill in their public `width`, `height`,
`interlaced`, `framerate` and `pixelformat` members. `dlplay` reads those fields
afterwards to choose the Decklink display mode. Members are deliberately public
("we're not designing a type library here"); follow that convention rather than
adding accessors.

`decode()` writes converted pixels directly into a caller-supplied Decklink buffer
and returns a `decode_t` carrying the size and the timestamp. `decode_t::size` is
a count of **bytes** for audio as well as video, so `dlplay` divides it by four to
get sample frames of the decoders' stereo 16-bit output.

### Audio decoders

With ffmpeg, MPEG audio (0x03/0x04, through the `mp3` decoder, which takes layers 1-3),
AAC (0x0F/0x11), AC-3 (0x81) and E-AC-3 (0x87) are decoded by `dlffaudio`: parser, then
decoder, then libswresample to 48kHz 16-bit stereo, which resamples 44.1 and 32kHz, upmixes mono and downmixes more channels. AC-3 and E-AC-3
downmix in the decoder (its `downmix` option), with the levels the stream carries. The
timestamp of a block is the frame's pts less the resampler's delay, counted on in output
samples, so any frame length works. The pts of a PES packet goes to the parser on its first
call only, as the parser otherwise gives it to every frame starting after that call.

AAC is ADTS or LATM/LOAS by the sync word of the first PES packet, not by the stream type.
ADTS can only signal Main, LC, SSR and LTP (and HE-AAC implicitly), so AAC-LD and AAC-ELD come
in LATM (0x11). ffmpeg decodes LC, HE-AAC v1/v2, LD and ELD; LTP in LD is not implemented, and
ELD with LD-SBR is untested. The profile is reported when the decoder is attached.

SMPTE 302M stays with `dlpcm` in both builds, as there are plans for it. `dlmpg123` and
`dlliba52` are only the `FFMPEG=0` fallback and are to go once `dlffaudio` has been used a
while.

### Audio channels

`dlplay`, `dlcard` and `dlsync` output `AUDIO_CHANNELS` (8, in `dlutil.h`) channels of
audio, with no option yet to change it. `audio_channels()` in `dlutil.cpp` reduces that to
the most the card reports in `BMDDeckLinkMaximumAudioChannels`, from the counts the SDK
accepts (2, 8, 16, 32, 64), so a card with 16 or more is ready for a larger count and a
card with fewer falls back with a message. A decoder reports how many channels its sample
frames have in its public `channels` (2 unless it sets it; only `dlpcm` does, with every
channel of a 302M stream, 2, 4, 6 or 8), so a decoded frame is `2*channels` bytes.
`dlplay` repeats those channels to fill the output with `duplicate_channels()`, so stereo
goes into every pair and 4-channel 302M plays as 1-4 then 1-4 again, and a card with fewer
channels than the stream takes the first ones. The output is a separate buffer, so the
scheduling offsets are in frames of `aud_channels*2` bytes;
`dlcard` and `dlsync` write the tone into every channel, from a block buffer allocated for
the channel count. `dlsync` captures as many channels as it sends, measuring lipsync in
each, with its arrays sized for `MAX_AUDIO_CHANNELS` (64). Changing the channel count on
the SDI makes the enc->dec chain tested restart, like a change of mode.


### Timebases

- `pts_t` — 90 kHz, as it comes out of the transport stream.
- `sts_t` — 180 kHz system timestamp, used for all Decklink scheduling. Every
  `ScheduleVideoFrame`/`ScheduleAudioSamples` call passes a timescale of `180000`.

### Pixel formats

Decoders produce planar YUV (`I420`/`I422`/`I444`, or `YU15`/`YU20` for 10-bit) and
`dlconv.cpp` packs it to what the card wants: `bmdFormat8BitYUV` (UYVY, rowbytes
`width*2`) or `bmdFormat10BitYUV` (v210, rowbytes `((width+47)/48)*128`). libyuv is
used where available with hand-written fallbacks in the same file. The v210 pack has an
SSSE3 inner loop (`pack_v210_groups_ssse3`, `target("ssse3")` and chosen at run time, so
the Makefile has no `-march`), byte identical to the scalar loop, which still does the
groups near the end of a row so the loads never leave it. It is limited by memory
bandwidth, about 4 ms for a 4K picture on one core, so it uses at most
`SIMD_CONVERT_THREADS` (2): more threads barely help and take CPU from the decoder's
frame threads, which at 2160p59.94 need nearly all of it. The scalar pack is compute bound
and uses half the online CPUs, as a guess at one per core (hyperthreads nearly double its
CPU for little gain), up to `CONVERT_THREADS` (16, from a 40 thread machine). Field-based
variants (`convert_top_field_*`, `convert_bot_field_*`) exist for interlaced output.

HEVC has no interlaced coding tools, so interlaced HEVC is coded as fields, each a picture of
half the height, flagged by the `pic_struct` SEI. ffmpeg's HEVC decoder marks only such a
picture as interlaced (with `AV_FRAME_FLAG_TOP_FIELD_FIRST` on a top field), so `dlffvideo`
takes that as field coding: it reports twice the height at half the picture rate, and
`weave_field()` writes each field into every other row with `convert_yuv_uyvy_rows` or
`convert_yuv10_v210_rows`, which take the plane strides and an output row pitch. A frame
starts with a field of the parity decoded first, is timed by its first field, and a lone
field is skipped. 720x240 fields therefore play as 480i29.97 (in the 486 line NTSC mode, as
a frame-coded 480i picture does) and 1920x540 as 1080i. A packet can leave more than one picture in the
decoder, so `decode()` takes a picture already held before sending another packet, or
`avcodec_send_packet` returns EAGAIN.

### Playout, threading and buffers

`dlplay` runs three concurrent things: the main thread decodes and schedules frames;
`callback::ScheduledFrameCompleted` posts a semaphore that the main loop waits on;
and a separate pthread runs `display_status` for the on-screen statistics line.

Playback prerolls `PREROLL_FRAMES` (60) frames before `StartScheduledPlayback`. A
history buffer of `PREROLL_FRAMES*3/2` completed frames is retained so pause mode can
step backwards — it must stay larger than the preroll depth or stepping breaks.

Playback starts at the timestamp of the first video frame. The audio of a transport
stream normally starts a little before the video, and a gap at the start of the video
output makes the card report every frame of the playout as displayed late, so the
audio ahead of the first frame is given up instead: the card discards samples
scheduled before the start time, which keeps everything after it in sync, and `dlplay`
reports how much audio that was at verbosity 1. A video with no timestamps of its own,
where the audio has them, starts with the audio instead.

`-~` plays the audio of a transport stream alone. The card refuses to start scheduled
playback without a video output ("access denied"), so the video output is enabled in the
mode given with `-s`, or else the mode the card is already sending
(`bmdDeckLinkStatusCurrentVideoOutputMode`, as `dlsync` reads it), so that what it is
connected to is not disturbed, or 720p59.94 as `dlcard` defaults to if the card is sending
nothing, and one black frame is scheduled
at the start time of the audio, which the card holds as nothing follows it. There is no
frame completion to wait on, so the loop sleeps 250ms between top-ups of the audio buffer,
and with `-c` it stops when the buffer has emptied after the last pass.

The status thread warns once, "cannot decode fast enough", when the video buffer has been empty and
frames late for `STARVED_SECONDS` (3) with fewer than 90% of the mode's frames played (`output_fps`). Frames late with
a full buffer is not that: it is the frame grid, or the timestamps.

Frame memory comes from `dlalloc`, a custom `IDeckLinkVideoBufferAllocator` (the SDK
14.3+ interface, replacing the old memory allocator) handing out a fixed pool of 256
`dlvideobuf` objects.

3:2 pulldown (soft telecine) is woven in software by the decoder, because the card cannot
repeat a field: `ScheduleVideoFrame` works in whole frames of the display mode. The output
is taken as a run of fields half a frame period apart (3003 at 29.97), alternating in
parity. Each decoded picture is shown for two of them, or three when `repeat_pict` is 1
(MPEG-2 repeat_first_field, or the top-bottom-top `pic_struct` of H.264), and each field
takes its own rows from the picture shown at that time, `dldecode::weave_pulldown()`, which
`dlffvideo` and `dlmpeg2` both call with the planes and flags of a picture. So four coded
frames become five output frames, each timed by its first field. The fields are timed by
counting, and a picture's timestamp is only taken when it is a frame or more from the
count: a 90kHz PTS cannot hold the 4504.5 of three fields, and a muxer can time a picture
of three fields in whole frames (x264's Matroska output remuxed by ffmpeg steps 4, 2, 2, 2
fields where the pictures are 3, 2, 3, 2). The count then only jumps by whole frames, and
not back. In `dlffvideo` the picture stays in `frame`, with
`got_frame` left set, while it has a field still to give to the next output frame.

ffmpeg reports such a stream as progressive 29.97, and its `field_order` goes by one
picture (brv_tdy_130611.ts starts with interlaced pictures and is still called
progressive). So for MPEG-2 `attach()` reads `progressive_sequence` from the sequence
extension itself, `find_progressive_sequence()`, and a sequence which is not progressive
is reported as interlaced whatever its pictures are. It also looks for the cadence: if the
first picture is progressive with no repeat it decodes a second into `probed`, as any two
pictures of the cadence include a repeat, and `decode()` gives that one out before any
other; this is what finds pulldown in H.264, which has no such flag to read. With
pulldown found the stream is reported as interlaced, which picks the 1080i59.94 mode.
Pulldown which starts later (bravo.m2v, animalplanet.m2v) is followed from its first
repeat if the stream was already taken as interlaced, without skipping a field as the
fields carry on from the pictures before, and only warned about if it was taken as
progressive, as the display mode is chosen by then. The cadence is followed for each
picture, not assumed: gladiator.1080i60.ts has short interlaced sections among the film.

The card reports every frame late once frames are scheduled off its frame grid, that is
other than a whole number of frame periods from the first. A loop of a transport stream
carries on from the highest timestamp of any pid, which for most streams is a whole number
of frames on but need not be (the end of gladiator.1080i60.ts gives 31.38 frames), and
then the whole second pass is late. So after a discontinuity the field clock
is moved to the nearest whole frame from the last output frame, and `pts_shift` carries
that on the timestamps of the rest of the pass, which moves the video up to half a frame
against the audio. `dlffvideo` does the same for a plain frame stream, putting the first picture of
a pass the nearest whole frame after the last (2160p59.94 was otherwise late for the whole second pass),
with the video again up to half a frame off the audio. Field-coded HEVC and `dlmpeg2` frames are not kept on the grid.

`dlmpeg2`, the `FFMPEG=0` decoder, has the sequence header before any picture, so it weaves
every interlaced sequence as fields from the start, repeat or not, and reports pulldown at
the first repeated field (`nb_fields` of 3). libmpeg2 keeps the displayed picture until it
is parsed again, so `held` points at its planes for the field left over. The timestamp is
the tag of the displayed picture, where the frame path still uses the current picture's.

An output frame starts with the field the display mode shows first, which `dlplay` sets
with `set_field_order()` from the mode's field dominance (lower for NTSC SD) and the `s`
key swaps. The first field of the first picture, and of the first after a discontinuity,
is skipped if it is the other one. After that fields are taken by the parity of their
place in the output, not by `AV_FRAME_FLAG_TOP_FIELD_FIRST`, which is right for a
progressive picture anywhere and for an interlaced one in a stream whose field parity
alternates as it must. In 4:2:0 the chroma of a progressive picture is shared by both
fields, exactly as the whole frame conversion does, but an interlaced picture has chroma
rows for each field. Frame doubling and tripling in a progressive sequence (`repeat_pict`
of 2 or 4) is not handled, nor is pulldown in `dlffmpeg`.

### Interactive keys in dlplay

Handled inline in the playout loop under `USE_TERMIOS` via the `dlterm` class:
`p`/space pause (then `j`/`k` or left/right arrows to step frames), `s` toggle
deinterlace field order, `v`/`V` adjust verbosity, `q`/Return/Esc quit.

## Conventions

- C-style C++: no exceptions, no smart pointers, `malloc`/`free`, `printf`-family
  output. Match it.
- All diagnostics go through `dlmessage`/`dlerror`/`dlexit`/`dlapierror`/`dlstatus`
  in `dlutil.cpp`, never bare `printf`. Gate chatty output on the `verbose` level.
- Every Decklink `HRESULT` is checked; report failures with `dlapierror`.
- Comments are lowercase `/* ... */`, one line, above the block they describe.
- Numeric command line arguments are parsed with `parse_int_arg` from `dlutil.cpp`,
  never `atoi`/`strtol` directly:

  ```c
  vid_pid = parse_int_arg(optarg, 2, 8191, "video pid");
  ```

  It rejects non-numbers, trailing junk, overflow and out-of-range values, calling
  `dlexit` with the option name and the offending string, so no separate range check
  is needed at the call site. The `name` argument is a human-readable noun phrase
  that gets embedded in the error message. Parsing is base 10, so hex is not
  accepted. Use bare `strtol` only where trailing text is legitimate, such as the
  first-octet multicast test on a dotted-quad address in `dlplay.cpp`.

## Testing

There is no automated test suite. Changes are verified by playing sample transport
streams out of a card. Several large sample streams sit untracked in the working
directory (MPEG-2, H.264 4:2:2 10-bit, and a CXP conformance stream) — leave them
untracked and do not add them to git.

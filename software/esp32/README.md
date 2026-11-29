# ESP32 Wheelwriter interface

`esp32_teletype/` is a full-duplex interface to the IBM Wheelwriter's internal
serial bus: it reads the commands the typewriter generates when keys are
pressed and reports them to the host as ASCII, and it turns ASCII from the host
into print commands on the same bus. The host sees an ordinary serial TTY, so
the typewriter behaves as a teletype.

```
make -C tests check        # host tests for the framing and command layers
arduino-cli compile --fqbn esp32:esp32:esp32 esp32_teletype
arduino-cli upload  --fqbn esp32:esp32:esp32 -p /dev/cu.usbserial-XXXX esp32_teletype
screen /dev/cu.usbserial-XXXX 115200
```

Control keys once connected: `^]` toggles the raw bus monitor, `^\` switches
the arbitration strategy, `^_` prints a status line.

## The bus

The expansion port carries a single open-collector wire shared by the Function
Board (keyboard) and the Printer Board (carrier, printwheel, platen). It is an
**Intel 8051 mode-2/3 9-bit asynchronous serial bus** — which is to say, a
plain UART with one extra data bit:

| | |
|---|---|
| Baud rate | 187500 (11.975 MHz crystal / 64), 5.333 µs per bit |
| Frame | 1 start bit (low), **9** data bits (LSB first), 1 stop bit (high) |
| Idle | high; any device may pull it low |
| Levels | 5 V |

This is the detail that makes everything else fall into place. Earlier work in
this repo described the frame as "10 pulses: a throwaway 0 to say someone is
writing, then nine bits" — that throwaway 0 is simply the UART start bit, and
the "weird old standard" is IBM's 4683 point-of-sale bus.

### Commands

Every command is a sequence of 9-bit words, and the receiving board
acknowledges each one before the next is sent:

```
0x121       attention — the only word with bit 8 set
<opcode>
<operands>  opcode dependent
```

Bit 8 is the 8051 multiprocessor "address" bit. Because it is set on the
attention word and on nothing else, commands are self-delimiting: a decoder
that joins mid-stream resynchronises on the next `0x121`.

| Opcode | Meaning | Operands |
|---|---|---|
| `0x003` | print a character | printwheel code, then microspaces to advance |
| `0x004` | strike through the correction tape | printwheel code, then microspaces |
| `0x005` | move paper | bit 7 = up, bits 0-4 = microlines |
| `0x006` | move carrier | bit 7 = right and bits 0-2 = high bits of distance, then low 8 bits |
| `0x007` | spin the printwheel (audible/visible ping) | — |
| `0x00E` | Code+key combination | scan code (bit 7 clear on a WW3, set on a WW6) |

Distances are in **microspaces** of 1/120", 10 to a character at 12 cpi.
Vertical movement is in **microlines** of 1/48", 16 to a line. A carriage
return is not its own command: it is "move the carrier *n* microspaces left",
so the distance from the left margin has to be tracked.

A printwheel code is a *position on the daisy wheel*, not a character: `a` is
code 1 at the 12 o'clock position, and counter-clockwise from there come `n`,
`r`, `m`, `c`, `s`, `d`, `h`... The translation tables are in
`ww_protocol.cpp`, along with a note about the two codes where the forward and
reverse tables disagree.

### Acknowledge, and why there are no delay constants

After each word, the receiving board replies with the all-zeros word `0x000` —
on the wire a start bit plus nine zero data bits, so 10 low bit times, 53.3 µs,
which is the "53.4 µs zero pulse" the top-level README describes. That reply is
the bus's flow control: wait for it and you cannot overrun the typewriter.
The older AVR code in this repo sprinkles `LETTER_DELAY` constants around
instead, which it needed because its bit timing was built from `nop` loops;
with RMT the timing is crystal-accurate and the acknowledge is enough.
`WW_POST_WORD_DELAY_US` in `ww_bus.h` is there if your machine disagrees.

### What a keypress looks like

Typing `a`, decoded from `software/python_scripts/siglent_scope/a.csv` — the
indented words are the Printer Board's replies:

```
121         attention
  000
00B
  000
121         attention
  000
00C         keyboard scan report
  000
004
  000
046
  06E       a reply carrying data rather than a plain acknowledge
121         attention
  000
003         print...
  000
001         ...printwheel code 1, which is 'a'
  000
00A         ...and advance 10 microspaces
  000
```

Note that a reply is not always `0x000` (see `0x06E` above), so a passive
listener cannot tell commands from replies by value alone. It works by
alternation instead: the two boards strictly take turns, and the attention word
re-anchors which board is speaking at the start of every command.

## Wiring

The ESP32 is **tapped onto** the bus, not interposed in it, so the typewriter
goes on working normally. Two pins, using the existing MOSFET shield:

| Pin | Direction | Connection |
|---|---|---|
| GPIO23 | out | gate of the n-channel MOSFET that pulls the bus low |
| GPIO5 | in | the bus line itself |

Driving GPIO23 high turns the MOSFET on and pulls the bus low, so transmit is
inverted; the firmware accounts for that. Receive reads the bus directly, and
the bus is 5 V while the ESP32 is 3.3 V — use a divider or a level shifter. If
your receive path inverts, set `WW_RX_INVERTED` to 1 in `ww_bus.h`.

Do not feed the typewriter's 5 V to the ESP32; power it from USB, which is how
the host talks to it anyway.

## Sharing the bus

There is no separate "bus busy" line — nothing in the expansion port or in any
published implementation has one — and there is no clock. The only thing
readable is the wire's own level, and that level *is* the data. That splits the
arbitration problem in two, and the halves are not equally easy:

**"Is somebody driving right now?"** is a genuine state read. Idle is high and
the bus is open-collector, so a low line proves somebody is transmitting. Both
modes below check it.

**"Is a multi-word command in progress?"** cannot be read from the level at
all, because between the words of a command the line returns to idle high and
is indistinguishable from a free bus. Nor can it be inferred from a timer.
Measured on this machine, from the captures in `software/python_scripts`:

| idle gaps | min | max |
|---|---|---|
| **within** one command | 26 µs | **112 µs** |
| **between** commands | **123 µs** | 438 µs |

Those ranges nearly touch, so no threshold separates them. The answer has to
come from protocol state — and the receive decoder already has it, because it
knows exactly where it is in the sequence it is reading.

Both strategies are built, switchable at run time with `^\` so they can be
compared on real hardware:

| `WW_ARB_TIMED` | `WW_ARB_PROTOCOL` (default) |
|---|---|
| Before each word, require the line high for `WW_BUS_FREE_US` (16 µs). | Also wait until `ww_sniffer_busy()` reports no command in flight. |
| Acquires per word. | Acquires once per host character — a command sequence is the real atomic unit, so a newline's return and line feed cannot be split. |
| Low latency, never blocks. | Printing pauses while somebody is typing. |
| **Will sometimes inject a word into the middle of somebody else's command.** | Correct as far as a tapped device can be. |

`^_` prints a status line with the mode, the framing-error count and how often
arbitration had to wait or gave up, which is what to watch when comparing them.

For commands whose opcode the decoder does not recognise there is no sequence
length to count down, so the bus is additionally presumed busy for
`WW_INTERFRAME_US` (150 µs) after the last word seen — longer than the largest
intra-command gap above, shorter than the smallest inter-command gap.

### What neither mode fixes

- **No collision detection.** Once RMT begins clocking out a frame we are blind
  for 58.7 µs and cannot abort. If a key is struck in the window where we
  commit to transmitting, the frame is corrupted and nobody notices. There is a
  path here that is currently unused: the capture channel is on a separate pin
  and keeps running during our own transmission, so our echo could be compared
  against what the bus actually showed and the command retried on mismatch.
- **Our own sequences are not atomic on the wire.** Holding the bus across a
  character stops *us* from interleaving, but between our words the Function
  Board can still start a command and split ours. Nothing short of a real
  arbitration line prevents that.

The reason the reference implementation does not face any of this is that it is
**interposed** between the Function and Printer boards rather than tapped onto
one wire — on each segment it is the only master, so the question never arises.
A tapped third device on a shared wire with no arbitration protocol is
best-effort by construction. If you want guaranteed behaviour, interposing with
two UARTs is the way.

## How the firmware is laid out

| File | |
|---|---|
| `ww_codec.{h,cpp}` | the framing, with no hardware in it: bit-slot durations for transmit, and runs-of-level to words for receive |
| `ww_bus.{h,cpp}` | ESP32 RMT plumbing, bus arbitration, acknowledge handshake |
| `ww_protocol.{h,cpp}` | printwheel tables, command builders, keystroke decoder |
| `esp32_teletype.ino` | the teletype itself: bus to host, host to bus |

Transmit builds one frame as a buffer of precisely timed levels and hands it to
**RMT**, the peripheral normally used for infrared remotes. Receive uses a
second RMT channel in capture mode, which timestamps every edge in hardware,
and reconstructs the frames from the recorded run lengths. Both run at 40 MHz
(`clk_div` 2), giving 213.33 ticks per bit.

Transmit bit slots are differences between *exact* edge times rather than a
single rounded per-bit constant, so the rounding error stays under one tick and
never accumulates: a frame comes out 58.675 µs against an ideal 58.667 µs,
0.014% long.

Only `ww_bus.cpp` is ESP32-specific. A bit-bang port for a part without RMT
replaces that one file and reuses the rest.

### Receive, in detail

RMT capture ends a chunk after 150 µs without an edge, and each chunk begins
where the bus left the idle state — a reliable place to resynchronise. Within a
chunk, each recorded run is divided by the bit period to recover how many
identical bits it stood for, and those bits are shifted into a frame assembler
that hunts for a start bit, takes nine data bits, and checks the stop bit. The
capture timeout has to exceed the longest run the bus ever holds, which is the
53.3 µs all-zeros acknowledge.

`ww_bus_framing_errors()` counts frames whose stop bit was not high. On a
healthy bus it stays at zero; a climbing count means wrong polarity, a bad
level shifter, or wrong timing.

### Known limitation

Because we are tapped onto the bus, the receiver also sees everything we
transmit, plus the replies to it. The firmware discards captured traffic while
it holds the bus, so **keystrokes made while the host is printing can be
lost**. See "Sharing the bus" above for why, and what a fix would take.

Local echo is free and unavoidable: the typewriter prints what you type by
itself. The host must not echo received characters back, or everything gets
struck twice. With `screen`, that is the default; with a custom client, turn
echo off.

## Credits

The protocol here was reverse engineered by
[tofergregg](https://github.com/tofergregg/IBM-Wheelwriter-Hack) (this repo),
with the identification of the bus as an 8051 9-bit serial bus by
[RussellSenior](https://github.com/RussellSenior), and command-set and
translation-table work by
[jim11662418](https://github.com/jim11662418/IBM_Wheelwriter_Teletype) and
[jkua](https://github.com/jkua/wheelwriter-interface). The tables in
`ww_protocol.cpp` are taken from jim11662418's STC implementation, which is the
most complete description of the command set published so far.

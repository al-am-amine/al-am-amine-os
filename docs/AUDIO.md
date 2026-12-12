# Audio: the phone as a receiver for your speakers

`alm-audio` turns the phone into a **Bluetooth and Wi-Fi audio receiver**. Plug your speakers or amplifier into the
3.5 mm jack, then send sound from a phone or a PC. Everything is controlled from the **Audio** app.

```
 Bluetooth A2DP ── SBC decoder ──┐
                                 ├─▶ ring buffer ─▶ DSP (double precision) ─▶ ALSA, 16-bit ─▶ jack / speaker
 Wi-Fi (Scream PCM, lossless) ───┘   jitter buffer      EQ · tone · balance · crossfeed · limiter · dither
```

When both sources play, Wi-Fi wins because it is lossless.

## Bluetooth

1. In **Audio**, make sure **Bluetooth receiver** is on.
2. On your phone or laptop, pair with **AL-AM-AMINE** and choose it as the audio output.

The sink advertises SBC in every mode (mono, dual, stereo, joint stereo) with bitpool 2–53, and reports its
delay to the sender so video stays in sync. The SBC decoder is written for this project. On the phone it matches
BlueZ's reference decoder to 70–75 dB SNR in every configuration, with zero CRC errors.

## Wi-Fi (lossless)

The Wi-Fi input speaks the [Scream](https://github.com/duncanthrax/scream) protocol: raw PCM over UDP port
**4010**, to the multicast group **239.255.77.77** by default, or unicast to the phone's IP address.

1. Install a Scream sender on the PC (on Windows, the Scream virtual sound card). Set it as the playback device.
2. Put the PC and the phone on the **same network**.
3. In **Audio**, turn **Wi-Fi lossless** on.

| | |
|---|---|
| Formats | 16, 24 or 32-bit; 44.1, 48 or 96 kHz (88.2 kHz is not supported by the DAC); the first two channels are used |
| Security | off by default; private addresses only; pin one sender with `set net_ip <ip>` |
| Latency | the jitter buffer is 100, 200, 400 or 800 ms (**Audio → Buffer**). Use a longer one on a weak Wi-Fi signal. |

## The sound chain

All processing is in 64-bit floating point, in this order:

1. **Preamp** (−12…+6 dB)
2. **10-band equalizer**, peaking filters at 31 Hz…16 kHz, Q 1.41, ±12 dB in 0.5 dB steps, with presets
   (Flat, Bass, Vocal, Bright, Warm, Loud)
3. **Bass** (120 Hz) and **treble** (8 kHz) shelves, ±12 dB
4. **Mono** (optional)
5. **Crossfeed** (optional): 700 Hz low-pass, 0.3 ms delay, for natural headphone listening
6. **Balance** and **volume**, with 15 ms glides (no zipper noise while a slider moves)
7. **Peak limiter** at −0.3 dBFS (80 ms release): EQ boosts never clip
8. **TPDF dither** to 16 bits

Filters that are set to 0 dB are bypassed, and a filter that switches on starts from a clean state (no pops). The
unit tests check exact gain, a transparent flat chain, balance, the limiter ceiling and mute.

## Output

| Mode | |
|---|---|
| **Auto** | jack when something is plugged in, otherwise the phone's speaker |
| **Jack only** | silent until a cable is plugged in (unplugging mutes at once) |
| **Speaker** | always the phone's speaker |

**Amplifier level** sets the analog stage. Keep it near 80 % and set loudness with **Volume**: the digital path stays
clean and the analog stage never clips. The DAC and amplifier switch off after 3 s of silence. While idle, the
engine sleeps until sound arrives.

## Control from a script

```sh
echo get           | busybox nc local:/tmp/alm/audio.sock     # status and every setting
echo 'set vol -18' | busybox nc local:/tmp/alm/audio.sock
echo save          | busybox nc local:/tmp/alm/audio.sock     # persist to /data/alm/audio.conf
```

Keys: `vol pre bass treble bal xfeed mono mute level out bt net net_ip buffer eq0`…`eq9`.

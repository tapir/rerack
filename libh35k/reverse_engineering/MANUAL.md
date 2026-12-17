# What the H3500 user's manual says about each algorithm

This is the manual's account of the algorithms, for porting them. It is a behavioural reference, not proof of firmware behaviour: where the two disagree, the firmware decides, and the facts it confirms go into `EFFECTS.md`.

`downloads/h3500.pdf` is scanned images. Printed page N is PDF page N+4; pages below are printed pages. The manual prints no defaults, so none appear here.

## General rules

**Parameter numbers.** Each parameter is printed with `#n`; the same number is its MIDI non-registered parameter number (CC 99/98 = NRPN MSB/LSB, CC 6/38 = data MSB/LSB). The 14-bit data value is two's complement, and the H3500 applies a change only when the data LSB arrives. Numbers are per algorithm. System parameters are fixed: input/output attenuators 8192..8195 (0 = on .. -48 = off), bypass 8196, soft function scalers 8208..8211 (-5000..5000 = 50 x displayed), function generator type 8216 (0..20), frequency 8217 (0..2000 = Hz x 100), amplitude 8218 (0..100); the trigger is also printed as 8217 (p. 33, not checked).

**Editing.** The knob and the up/down buttons step a parameter; the keypad enters a number. On "Coarse, Fine" pitch parameters the knob steps 100 cents; Multi-Shift says pressing the softkey again steps 1 cent.

**Expert Mode.** Most algorithms hide further parameters behind an `( expert )` softkey; they edit like the others. Some algorithms group parameters under other softkeys instead (EQ, Gate, Quickset, Tedium, ...). The Page column names the page.

**Levels.** Each program stores four offsets, Left In, Right In, Left Out, Right Out, -48..48 dB, set from the program's `( levels )` softkey. The analog attenuators get master + offset, limited to 0..-48 dB (-48 = off); a master at off stays off. MIDI Volume (CC 7, MSB only) scales the output levels. These are analog trims and are listed per algorithm only for their numbers.

**Mix.** Every algorithm has a 0..100 % dry/wet Mix (50 % = equal dry and wet). The manual never says whether Mix or Feedback is analog; the firmware decides (`AGENTS.md`, decision 3).

**Specifications (p. 6).** 16-bit, 44.1 kHz; 5 Hz..20 kHz +/-1 dB; delay up to 23.7 s; pitch 3 octaves up, 3 down. The algorithm sections give each delay's own maximum, which the port must hold to.

**Parameter modulation (pp. 12-17).** A parameter can be patched to a MIDI controller, the Function Generator or a Soft Function. The front-panel value is a base the controller adds to or subtracts from; `( range )` sets the change over the controller's full range, `( per note )` the change per half-step, `( amount )` the depth as a percentage of the parameter's range. Trigger parameters (Stutter's trigger keys) take triggers only. The Function Generator is an internal LFO: seven continuous types (ramp, sine, triangle, peak, square, sample and hold, random) and twelve one-shot types, with Amount (% of full scale) and Rate. Soft Functions are four user parameters (Knob 1..4), each patched to one or more parameters, with Sens (resolution) and Polarity (0..100 or -100..100). `Mod= Off` freezes modulated values without resetting them; `ModReset` zeroes all modulation. The manual gives no update rate or smoothing for any of this. `mod` in a Notes column means the manual prints "Modulation" beside the parameter.

**Not ported:** Levels Mode, bypass, programs, MIDI, Soft Functions, the Function Generator and Parameter Modulation.

## 100 Diatonic Shift (printed pages 45-47)

**Channels:** mono in (L+R summed), stereo out.

**Signal flow:** L+R -> sum with both feedbacks -> Delay (shared, up to 1 s) -> Pitch Tracking -> Left Voice and Right Voice shifters -> Left/Right Output. Left Feedback and Right Feedback return each output to the one input sum. Mix and Feedback are drawn as gains.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 5 | Left Voice | 21 choices | main | mod; -octave, -seventh, -sixth, -fifth, -fourth, -third, -second, unison, +second .. +octave, lo ton ped, lo dom ped, hi ton ped, hi dom ped, scale 1, scale 2 |
| 6 | Right Voice | as Left Voice | main | mod |
| 35 | Quantize | on, off | main | pitch-corrects both channels to the nearest even-tempered note |
| 7 | Delay | 0..1000 ms, 1 ms | main | mod; both voices |
| 0 | Left Mix | 0..100 % | main | mod |
| 1 | Right Mix | 0..100 % | main | mod |
| 2 | L Feedback | 0..100 % | main | mod |
| 3 | R Feedback | 0..100 % | main | mod |
| - | Tune | -50..+50 cents | main | reference pitch; set by playing a note and pressing Enter |
| - | Shownote | display only | main | input note, middle C = C5 |
| 4 | Key | C, C#, D, D#, E, F, F#, G, G#, A, A#, B | main | major, relative minor or the other five modes |
| 11-22 | Scale 1 | 12 notes, each an Interval | Expert | one parameter per chromatic note C..B |
| 23-34 | Scale 2 | as Scale 1 | Expert | |
| - | Note | C Db D Eb E F Gb G Ab A Bb B | Expert | selects which Scale entry Interval edits |
| - | Interval | -2400..+1200 cents | Expert | harmony for that Note; 0 = none |
| 8 | Low Note | 9 Hz..C7 | Expert | lower = longer shifter delay |
| 9 | High Note | C4..C8 | Expert | |
| 10 | Source | polyphonic .. solo | Expert | star position |
| 11-14 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- The tracker finds the input note and picks the in-key interval for it from Key (or the user scale).
- Quantize example: unison on a 447 Hz A gives A-440; +fifth then gives 659.255 Hz.
- With unison, feedback is a plain delay; with a shift, it makes in-key arpeggios. Both feedbacks return to one point: high settings of both can be unstable.
- Anomaly (checked, p. 47): Scale 1 is #11-22 and the Levels are also #11-14.

## 101 Layered Shift (printed pages 48-49)

**Channels:** text says it uses the left input; the diagram sums L+R. Stereo out.

**Signal flow:** L+R -> sum with both feedbacks -> L Delay -> Left Shift -> Left Output, and R Delay -> Right Shift -> Right Output. A Deglitch block reads both delays and drives both shifters. Each output feeds back through its gain to the shared input sum.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 4 | L Coarse, Fine | -2400..1200 cents | main | mod; coarse 100 cents |
| 6 | R Coarse, Fine | -2400..1200 cents | main | mod |
| 5 | L Delay | 0..1000 ms, 1 ms | main | mod |
| 7 | R Delay | 0..1000 ms, 1 ms | main | mod |
| 2 | L Feedback | 0..100 % | main | mod |
| 3 | R Feedback | 0..100 % | main | mod |
| 0 | L Mix | 0..100 % | main | mod |
| 1 | R Mix | 0..100 % | main | mod |
| 11 | Sustain | on, off | main | loops one pitch period, input off |
| 8 | Low Note | 9 Hz..C7 | Expert | lower = longer shifter delay |
| 9 | High Note | C4..C8 | Expert | |
| 10 | Source | polyphonic .. solo | Expert | |
| 12-15 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Range one octave up, two down.
- Sustain freezes the input; changing Delay while sustaining plays through the 1.5 s of audio held before Sustain.
- Feedback: plain delay at zero shift, arpeggios with shift and delay, pitch smears without delay. Both feedbacks return to one point; high settings of both can be unstable.

## 102 Dual Shift (printed pages 50-51)

**Channels:** stereo in, stereo out; two independent channels.

**Signal flow:** per channel: input -> sum -> Delay -> Shift -> output, the output fed back through its gain to that channel's sum. One Deglitch block sits between the two chains; no audio crosses.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 4 | Left Coarse, Fine | -2400..1200 cents | main | mod |
| 6 | Right Coarse, Fine | -2400..1200 cents | main | mod |
| 5 | Left Delay | 0..500 ms, 1 ms | main | mod |
| 7 | Right Delay | 0..500 ms, 1 ms | main | mod |
| 2 | Left Feedback | 0..100 % | main | mod; left out -> left in |
| 3 | Right Feedback | 0..100 % | main | mod |
| 0 | Left Mix | 0..100 % | main | mod |
| 1 | Right Mix | 0..100 % | main | mod |
| 11 | Sustain | on, off | main | as 101 |
| 8 | Low Note | 9 Hz..C7 | Expert | |
| 9 | High Note | C4..C8 | Expert | typical ranges: high voice C3-C6, low voice C2-C5, electric guitar E2-C6, bass E1-C4, flute C4-C7, trumpet E3-C7 |
| 10 | Source | polyphonic .. solo | Expert | |
| 12-15 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Feedback and Sustain behave as in 101.

## 103 Stereo Shift (printed pages 52-53)

**Channels:** true stereo in, stereo out.

**Signal flow:** L and R -> sums -> Stereo Delay -> Stereo Shift -> L and R out, each output fed back to its own sum by one Feedback. Deglitch looks at both channels without mixing them, so both shift with the same splices.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 6 | Coarse, Fine | -2400..1200 cents | main | mod; both channels |
| 7 | Delay | 0..500 ms | main | mod; both channels |
| 1 | Feedback | 0..100 % | main | mod |
| 0 | Mix | 0..100 % | main | mod |
| 8 | Low Note | 9 Hz..C7 | Expert | |
| 9 | High Note | C4..C8 | Expert | |
| 10 | Source | polyphonic .. solo | Expert | |
| 11 | Deglitch Mode | Lock to chan. 1, chan. 1 and chan. 2 | Expert | lock for mono fed to both inputs |
| 12-15 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Anomaly (checked, p. 52): #2-#5 are not used.

## 104 Reverse Shift (printed pages 54-55)

**Channels:** text says one in, two out; the diagram sums L+R. Stereo out.

**Signal flow:** L+R -> sum with both feedbacks -> L Rev. Shift -> Left Output and R Rev. Shift -> Right Output; each output feeds back through its gain to the shared sum.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 4 | L Coarse, Fine | -2400..1200 cents | main | mod |
| 6 | R Coarse, Fine | -2400..1200 cents | main | mod |
| 5 | L Length | 0..1400 ms, 1 ms | main | mod; reverse splice length |
| 7 | R Length | 0..1400 ms, 1 ms | main | mod |
| 2 | L Feedback | 0..100 % | main | mod |
| 3 | R Feedback | 0..100 % | main | mod |
| 0 | L Mix | 0..100 % | main | mod |
| 1 | R Mix | 0..100 % | main | mod |
| 8-11 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Each side records Length of input and plays it backwards while recording the next; the average delay is half the setting.
- No Expert page (no Low Note, High Note, Source).
- Feedback at zero shift is a backward delay; with shift, backward arpeggios. Both feedbacks return to one point.

## 105 Swept Combs (printed pages 56-59)

**Channels:** mono (left input only) or stereo in, by Stereo/Mono; stereo out.

**Signal flow:** input -> six parallel lines, each: sum -> Delay n (swept) -> Level n -> Pan n -> L/R output sums, with Feedback n from the delay output back to its sum. One sweep generator per delay adds a random modulation (Sweep x Depth) to the delay time. In Stereo, lines 1-3 take the left input and 4-6 the right (with pans 1-3 left, 4-6 right and Width 100 % the two halves are independent).

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 2 | m Delay | 0..100 % | main | mod; scales the six Delays |
| 3 | m Rate | 0..100 % | main | mod; scales the six Rates |
| 8 | m Depth | 0..100 % | main | mod; scales the six Depths |
| 9 | m Fdback | -100..100 % | main | mod; scales the six Fdbacks; negative inverts |
| 10 | Width | -100..100 % | main | mod; scales the six Pans: 0 = all centre, -100 = mirrored |
| 7 | Repeat | on, off | main | freezes and loops the delay lines |
| 0 | Mix | 0..100 % | main | mod |
| 4 | Glide Speed | 0..100 | Expert | 100 fast, 0 very slow |
| 5 | Glide Enable | on, off | Expert | |
| 6 | Stereo/Mono | Stereo, Mono | Expert | |
| 23-28 | Rates 1-6 | 0..100 | Expert | sweep rate per line |
| 17-22 | Depths 1-6 | 0..100 % | Expert | sweep depth per line |
| 11-16 | Delays 1-6 | 0..200 ms, 1 ms | Expert | |
| 35-40 | Fdbacks 1-6 | -100..100 % | Expert | |
| 41-46 | Pans | -10..10 | Expert | -10 hard left, 0 centre, 10 hard right |
| 29-34 | Levels | 0..100 % | Expert | per-line mixer faders; the only per-line values without a master |
| 47-50 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Masters scale proportionally: m Delay 50 % turns 40/70/100 ms into 20/35/50 ms; the displays do not change.
- The sweep is random, not a periodic wave.
- Glide moves the delay time smoothly. With Repeat on, a Delay change without glide changes the loop length; with glide it also changes pitch.
- Anomaly (transcription, not checked): #1 is not used.

## 106 Swept Reverb (printed pages 60-62)

**Channels:** text says two in, two out; the diagram draws only Left Input. Stereo out.

**Signal flow:** input -> six swept delay lines, each with feedback, as in 105 -> Reverb Network -> Left/Right Output. One random sweep generator per delay.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 2 | m Delay | 0..100 % | main | mod |
| 3 | m Rate | 0..100 % | main | mod |
| 8 | m Depth | 0..100 % | main | mod |
| 1 | Fdback | -100..100 % | main | mod; all six line feedbacks together |
| 0 | Mix | 0..100 % | main | mod |
| 7 | Repeat | on, off | main | as 105 |
| 4 | Glide Speed | 0..100 | Expert | |
| 5 | Glide En | on, off | Expert | |
| 23-28 | Rates 1-6 | 0..100 | Expert | |
| 17-22 | Depths 1-6 | 0..100 % | Expert | |
| 11-16 | Delays 1-6 | 0..225 ms | Expert | |
| 29-32 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- No per-line feedback, pan or level.
- Anomaly (transcription, not checked): #6, #9 and #10 are not used.

## 107 Reverb Factory (printed pages 63-65)

**Channels:** diagram: Left Input only; stereo out.

**Signal flow:** input -> Delays 1-6 (parallel) -> "Decay On/Off, EQ On/Off" -> Reverb Network -> L/R out. A gate (Speed, Threshold, Time) on the input switches decay and EQ between the On and Off sets.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 1 | Predelay | 0..500 ms, 1 ms | main | |
| 2 | On Decay | .1 s..inf.+5 | main | mod; decay while the gate is open |
| 3 | Off Decay | .1 s..inf.+5 | main | mod; decay while it is closed |
| 4 | Gate Time | 0..25 s | main | mod; retriggerable |
| 0 | Mix | 0..100 % | main | mod |
| 5 | On L Freq | 50, 100, 200, 400 Hz | Expert (EQ) | low crossover, gate open |
| 6 | On Low dB | -6..0 dB, 1 dB | Expert (EQ) | cut below the crossover |
| 7 | On H Freq | 2, 4, 8, 12 kHz | Expert (EQ) | high crossover |
| 8 | On HidB | -6..0 dB, 1 dB | Expert (EQ) | cut above the crossover |
| 9 | Off L Freq | 50, 100, 200, 400 Hz | Expert (EQ) | gate closed |
| 10 | Off Low dB | -6..0 dB | Expert (EQ) | |
| 11 | Off H Freq | printed 50, 100, 200, 400 Hz | Expert (EQ) | "same as On H Freq" |
| 12 | Off Hi dB | -6..0 dB | Expert (EQ) | |
| 13 | Speed | 0..100 | Gate | how long the input must exceed Threshold |
| 14 | Threshold | 1..100 % | Gate | |
| 15 | Enable | Enabled, Disabled | Gate | disabled: On EQ only |
| 16-21 | Delays 1-6 | 0..5000 samples | Delays | about 44 samples per ms |
| 22-25 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- "inf." decays do not decay; inf. with a positive number after it grows in level.
- A trigger while the gate is open restarts Gate Time in full.
- Anomaly (checked, p. 65): Off H Freq is printed 50..400 Hz although it is described as the same as On H Freq (2..12 kHz).
- Modulation marks: checked for #0 and #2-#21.

## 108 Ultra-Tap (printed pages 66-70)

**Channels:** mono in (L+R summed in Stereo, left only in Mono), stereo out.

**Signal flow:** input -> sum -> Allpass 1-4 in series (the Diffusor) -> a 12-tap delay line. Each tap -> Level -> Pan -> L/R out. Feedback recirculates one tap (Fb Tap) to the input.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 2 | Length | 1..100 % | main | scales all twelve tap delays |
| 3 | Diffusor | 0..100 % | main | mod; scales the four all-pass delays |
| 4 | Width | -100..100 % | main | mod; scales the twelve pans as in 105 |
| 49 | Feedback | -100..99 % | main | mod; 0 % = one repeat, -100 % = infinite |
| 0 | Left Mix | 0..100 % | main | mod |
| 1 | Right Mix | 0..100 % | main | mod |
| 5 | Stereo/Mono | Stereo, Mono | Expert | mod; Stereo adds R to L |
| 50 | Fb Tap | tap 1..12 | Expert | |
| 6 | Spacing | 6 choices | Quickset | Constant, Linear Decreasing, Exponential Decreasing, Linear Increasing, Exponential Increasing, Random Spacing |
| 7 | Weights | 6 choices | Quickset | same six shapes, for tap levels |
| 8 | Pans | 9 choices | Quickset | Panned Center, Panned Left, Panned Right, Alternating Left and Right, Left to Right Sweep, Right to left Sweep, Spread from Center, Merge to Center, Random Pans |
| 9-20 | Tap Delay 1-12 | 0..1450.0 ms | Tedium | time from the previous tap |
| 21-32 | Tap Level 1-12 | 0..100 % | Tedium | |
| 33-44 | Pan Taps | -11..11 | Tedium | -11 hard left, 11 hard right |
| 45-48 | All-pass delays | 0..800 ms, .1 ms | Tedium | |
| 50-53 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Tap delays add up: all 20 ms puts tap 2 at 40 ms. Their sum may not exceed 1450.0 ms; the sum of taps and all-pass delays may not exceed 1450 ms; an edit past a limit shows "OOPS" and stops.
- A Quickset choice overwrites the Tedium values. Alternating pans tap 1 hard left, tap 2 hard right; Left to Right Sweep steps from hard left to hard right; Spread from Center starts at centre and alternates outwards to hard left; Merge to Center starts hard right and ends at centre.
- Anomalies (checked, pp. 67, 70): #50 is both Fb Tap and Left In. The all-pass step is printed ".1 millisecond (1/10,000 of a second)". The section and softkey are "Tedium".

## 109 Long Digiplex (printed pages 71-72)

**Channels:** mono in (Left Input), the same output on both channels.

**Signal flow:** input -> sum -> Delay (Glide on its time) -> Left and Right Output; the delay output feeds back to the sum. No dry path is drawn.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 1 | Delay | 0..1400 ms, 1 ms | main | mod |
| 2 | Feedback | -100..99 % | main | mod; 0 % = one repeat, -100 % = infinite |
| 3 | Repeat | on, off | main | loops up to 1.4 s until pressed again |
| 4 | Mix | 0..100 % | main | mod |
| 5 | Glide Speed | 0..100 | Expert | 100 fast, 0 very slow |
| 6 | Glide Enable | on, off | Expert | "normally on" |
| 7-10 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Glide makes delay changes without pops.
- Anomaly (checked, p. 71): no #0. Feedback runs -100..99 %, and -100 %, not +99 %, is the infinite setting (recommended for tape loops).

## 110 Dual Digiplex (printed pages 73-74)

**Channels:** stereo in, stereo out; Mono feeds the left input to both delays.

**Signal flow:** per channel: input -> sum -> Delay (Glide) -> output, with feedback to the sum.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 2 | L Delay | 0..700 ms, 1 ms | main | |
| 8 | R Delay | 0..700 ms, 1 ms | main | |
| 3 | L Feedback | -100..99 % | main | |
| 9 | R Feedback | -100..99 % | main | |
| 0 | L Mix | 0..100 % | main | |
| 1 | R Mix | 0..100 % | main | |
| 7 | Repeat | on, off | main | loops up to 1.4 s |
| 4 | Glide Speed | 0..100 | Expert | |
| 5 | Glide Enable | on, off | Expert | "normally on" |
| 6 | Stereo/Mono | Stereo, Mono | Expert | |
| 10-13 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Modulation marks: not transcribed.

## 111 Patch Factory (printed pages 75-77)

**Channels:** diagram: Left Input only; stereo out.

**Signal flow:** freely patched modules: Noise Gen, Scale 1/2, Delay 1/2, SHIFT (pitch shifter with its own P Delay in front), Sum 1/2 (two inputs each), Filter 1/2 (HP, LP and BP outputs).

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | Cutoff 1 | 0..7000 Hz | main | 3 dB point, or band centre |
| 1 | Cutoff 2 | 0..7000 Hz | main | |
| 2 | Q Factor 1 | 0..1.000 | main | 1 = oscillates at the centre |
| 3 | Q Factor 2 | 0..1.000 | main | |
| 4 | Delay 1 | 0.0..500.0 ms, 0.1 ms | main | |
| 5 | Delay 2 | 0.0..500.0 ms, 0.1 ms | main | |
| 6 | Scale 1 | -100.0..100.0 % | main | negative inverts |
| 7 | Scale 2 | -100.0..100.0 % | main | |
| 8 | Coarse, Fine | -4800..1200 cents | main | |
| 9 | P Delay | 0..500 ms | main | |
| 10 | Left Mix | 0..100 % | main | |
| 11 | Right Mix | 0..100 % | main | |
| 12-15 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |
| 16 | Low Note | 9 Hz..C7 | Expert (Deglitch) | |
| 17 | High Note | C4..C8 | Expert (Deglitch) | |
| 18 | Source | polyphonic .. solo | Expert (Deglitch) | |
| 19-31 | patch destinations | one source each | patch | see below |

**Destinations #19-31:** Filt 1 In, Filt 2 In, Delay 1 In, Delay 2 In, Scale 1 In, Scale 2 In, Sum 1a In, Sum 1b In, Sum 2a In, Sum 2b In, Shift In, L Output, R Output.

**Sources:** Left Input, Sum 2, Delay 2, Scaler 2, Lowpass 2, Bandpass 2, Highpass 2, Pitch Shift, Sum 1, Delay 1, Scaler 1, Lowpass 1, Bandpass 1, Highpass 1, Noise Gen, Null Input.

- Noise Gen patched to an output gives full-scale white noise. Turn levels down before repatching.
- Modulation marks: not transcribed.

## 112 Stutter (printed pages 78-81)

**Channels:** L+R summed, stereo out.

**Signal flow:** L+R -> two chains, Pitch Shift -> Delay -> Left Output and Pitch Shift -> Delay -> Right Output, each with feedback. A Stutter Control drives both shifters and delays from the trigger keys or an automatic sequencer.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0-3 | Trigger1-Trigger4 | trigger | main | fire what is patched to the key |
| 4 | Auto On/Off | On, Off | main | automatic sequencer |
| 5 | Speed | 0..100 | main | sequencer rate: 0 rare, 100 constant |
| 6 | Program | total random, random sweep, random pitch, just stutter | main | what the sequencer fires |
| 7 | Left Mix | 0..100 % | main | |
| 8 | Right Mix | 0..100 % | main | |
| 9-12 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |
| 13 | Length 1 | 0..500 ms | Expert (Stutter) | repeated segment |
| 14 | Length 2 | 0..500 ms | Expert (Stutter) | |
| 15 | Count 1 | 0..16 | Expert (Stutter) | repeats |
| 16 | Count 2 | 0..16 | Expert (Stutter) | |
| 17-24 | Trigger 1a, 1b .. 4a, 4b | trigger list | Expert (Triggers) | two effects per key |
| 25 | l coarse, fine | -4800..1200 cents | Expert (Sweep) | |
| 28 | r coarse, fine | -4800..1200 cents | Expert (Sweep) | |
| 26 | l delay | 0..500 ms | Expert (Sweep) | |
| 29 | r delay | 0..500 ms | Expert (Sweep) | |
| 27 | l fdbck | 0..100 % | Expert (Sweep) | |
| 30 | r fdbck | 0..100 % | Expert (Sweep) | |
| 31, 35 | up1 rate, up2 rate | 0..100 | Expert (Sweep) | sweep generator 1/2, upward rate |
| 32, 36 | up1 max, up2 max | 0..100 | Expert (Sweep) | top pitch |
| 33, 37 | dn1 rate, dn2 rate | 0..100 | Expert (Sweep) | downward rate |
| 34, 38 | dn1 min, dn2 min | 0..100 | Expert (Sweep) | bottom pitch |
| 39, 40 | rand1 max, rand2 max | -1200..1200 cents | Expert (Sweep) | limit of the random pitch |
| 41 | Low Note | 9 Hz..C7 | Expert (Deglitch) | |
| 42 | High Note | C4..C8 | Expert (Deglitch) | |
| 43 | Source | polyphonic .. solo | Expert (Deglitch) | |

**Trigger list:** no action; stut1 l/r/l&r; stut2 l/r/l&r; rands l/r/l&r (random stutter); swpu1, swpu2 l/r/l&r (sweep up); swpd1, swpd2 l/r/l&r (sweep down); sw lu/rd and sw ld/ru (opposite sweeps); rpit1, rpit2 l/r/l&r (random pitch shift); zero1, zero2 l/r/l&r (sweep generator and channel back to no shift).

- A key fires its a and b effects at once.
- Program: total random = stutters, sweeps and pitch shifts; random sweep, random pitch and just stutter fire one kind only.
- Modulation marks: not transcribed; the trigger keys are trigger parameters.

## 114 Dense Room (printed pages 82-83)

**Channels:** diagram: Left Input only; stereo out.

**Signal flow:** input -> Predelay -> Diffusion (three all-passes) -> Reverberator (High Cut, Delays 1-6, Reverb Time, Size) -> Output Levels & Pans -> L/R out. An Early Mix/Pan path goes straight to the output sums.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | Predelay | 0..500 ms | main | |
| 1 | Rev Time | 0.1 s..infinity | main | |
| 2 | High Cut | 0..100 % | main | higher = warmer |
| 3 | Size | 0..100 % | main | scales all delay lengths |
| 4 | Position | Front..Rear | main | listener position |
| 5 | Pan | Pan Left..Pan Right | main | |
| 6 | Early Mix | 0..100 % | main | 0 = coherent, higher = diffuse |
| 7 | Diffusion | 0..100 % | main | |
| 8 | Mix | 0..100 % | main | |
| 9-14 | Delay 1-6 | 0..5000 samples | Expert | 1 sample = 22 us |
| 15-17 | Allpass Delay 1-3 | 0..5000 samples | Expert | |
| 18-20 | Allpass Gain 1-3 | 0..100 % | Expert | |
| 21-26 | Pan 1-6 | Left..Right | Expert | |
| 27-32 | Level 1-6 | -100..100 % | Expert | early-response envelope |
| 33-36 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Reverb Factory without the gate and parametric EQ, with denser early response.
- Modulation marks: not transcribed.

## 115 Vocoder (printed pages 84-85)

**Channels:** Left In = synthesis (instrument), Right In = analysis (voice); pseudo-stereo out.

**Signal flow:** Right In -> Analysis -> controls the Synthesis Filter; Left In -> Synthesis Filter -> Pseudo-Stereo -> L/R out.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | Formant Speed | 0..100 % | main | how fast the filter follows the spectrum |
| 1 | Envelope Speed | 0..100 % | main | how fast it follows articulation |
| 2 | Formant Shift | 0..100.0 % | main | |
| 3 | Depth | 0..100 % | main | pseudo-stereo depth; 0 = mono |
| 4 | Width | 0..10.0 ms | main | pseudo-stereo width |
| 5 | Mix | 0..100 % | main | |
| 6 | Max Resonance | 0..100.0 % | Expert | |
| 7 | Min Error | 0..100.0 % | Expert | how closely the filter tracks |
| 8 | Threshold | 0..100 % | Expert | noise gate on the analysis |
| 9-12 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Modulation marks: not transcribed.

## 116 Multi-Shift (printed pages 86-88)

**Channels:** stereo in, stereo out.

**Signal flow:** each input -> sum -> a pitch shifter (Shift) and a plain delay tap (Delay): four outputs, each with a level and pan into L/R out. Each sum takes two patched feedbacks, chosen from the four outputs and scaled by the global Feedback. Each shifter can run forward or reverse (as 104).

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | L Coarse/Fine | -3600..3600 cents, 100 or 1 cent | main | mod |
| 3 | R Coarse/Fine | -3600..3600 cents | main | mod |
| 1 | L Pitch Delay | 0..675 ms | main | mod |
| 4 | R Pitch Delay | 0..700 ms | main | mod |
| 2 | L Delay | 0..675 ms | main | mod; dry tap |
| 5 | R Delay | 0..700 ms | main | mod |
| 6 | Mix | 0..100 % | main | mod |
| 7 | Feedback | printed "0 to 10.0 milliseconds" | main | mod; scales all four feedbacks |
| 8 | Image | L<->R..R<->L | main | mod; output width, with the Pans |
| 9-12 | L Pitch Level, R Pitch Level, L Delay Level, R Delay Level | -100..100 % | Expert (Outputs) | negative inverts |
| 13-16 | L Pitch Pan, R Pitch Pan, L Delay Pan, R Delay Pan | Pan Left..Pan Right | Expert (Outputs) | |
| 17, 18 | L Feedback 1, 2 | -100..100 % | Patching | scaled by #7 |
| 21, 22 | R Feedback 1, 2 | -100..100 % | Patching | |
| 19, 20 | Left fb1=, Left fb2= | l pitch, r pitch, l delay, r delay | Patching | source |
| 23, 24 | Right fb1=, Right fb2= | as above | Patching | some combinations are unstable |
| 25, 29 | L Direction, R Direction | Forward, Reverse | Control | |
| 26, 30 | L Xfade, R Xfade | Slow, Fast | Control | Fast = old shifter, Slow = glitchless micro-pitch |
| 27, 31 | L Deglitch, R Deglitch | On, Off | Control | Off = fixed splice, no analysis |
| 28, 32 | L Splice, R Splice | 1..700 ms | Control | maximum splice; >= 43 ms turns deglitching off |
| 34-37 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Splice plays the part of Low Note: 13 ms for a guitar's low E, 26 ms for a bass's. Large values are for reverse shifting.
- Pitch Delay should be above zero, typically equal to Splice.
- Anomalies (checked, pp. 86-88): left delays stop at 675 ms, right at 700 ms. Feedback's range is printed in milliseconds. #33 is not used.

## 117 Band Delay (printed pages 89-91)

**Channels:** L+R summed, stereo out.

**Signal flow:** input sum -> eight parallel taps, each Delay n -> bandpass Filter n -> Output n -> Pan n -> L/R out. The output feeds back through Feedback Delay and Fbk Amt to the input sum.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | Delay | 0..100.00 % | main | scales the eight delays; knob coarse, arrows fine |
| 1 | Frequency | -128..128 notes | main | added to every filter, in semitones |
| 2 | Q Factor | 0..100.00 % | main | mod; scales every Q |
| 8 | Global Pan | L - R..R - L | main | mod; width |
| 58 | Feedback Delay | 0..1485.0 ms | main | mod |
| 59 | Feedback | -100.00..100.00 % | main | mod |
| 3 | Mix | 0..100 % | main | mod |
| 9, 15, 21, 27, 33, 39, 45, 51 | F1-8 Frequency | 0..12800 cents | Expert | |
| 10, 16, 22, 27, 34, 40, 46, 52 | F1-F8 Q Factor | 0..999 | Expert | 999 almost oscillates |
| 11, 17, 23, 28, 35, 41, 47, 53 | F1-F8 Delay | 0..1496.0 ms | Expert | at Delay = 100 % |
| 12, 18, 24, 29, 36, 42, 48, 54 | F1-F8 Output | -100..100 % | Expert | |
| 13, 19, 25, 30, 37, 43, 49, 55 | F1-F8 Pan | left..right | Expert | |
| 14, 20, 26, 31, 38, 44, 50, 56 | F1-F8 Note | Cx..G9 | Expert | |
| 57 | Note Mode | off, routed, ordered, circular | Expert | MIDI sets the Notes |
| 4-7 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- A filter's centre = Frequency + Fn Frequency + Fn Note: -12, 200 cents and C4 give D3.
- Higher Q raises the filter's gain; high Q can distort.
- Note Mode: routed tunes filters to the held keys, lowest first, repeating if fewer than 8; ordered tunes filters 1..8 in playing order, restarting at 1 once all keys are up; circular never restarts.
- Anomaly (checked, p. 90): the step is 6 per filter, but filter 4's Q, Delay, Output, Pan and Note are printed one lower (27, 28, 29, 30, 31), so #27 appears twice and #32 never. Delay, Output and Pan (p. 91) as transcribed.
- Modulation marks: checked for #2, #3, #8, #58, #59 and the Expert parameters (none).

## 118 String Modeller (printed pages 92-95)

**Channels:** mono in (Left In), stereo out.

**Signal flow:** Left In (In Amt) plus noise through Highpass, Bandpass and Lowpass filters (High, Band, Low Amt) -> six Voices (string resonators) -> sum -> Chorus -> L/R out. Each Voice: Gate on its input -> sum with a feedback loop through a Delay and a Filter. Chorus: In + delayed In to one output, In - delayed In to the other.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | Pitch | -100.00..100.00 notes | main | mod; tuning relative to A440 |
| 7 | Offset | -100.00..100.00 notes | main | mod; added to incoming MIDI notes |
| 1 | Decay | 0..100 | main | mod; decay while the key is held |
| 2 | Release | 0..100 | main | mod; decay after note-off |
| 3 | Sustain | on, off | main | mod; sustain pedal |
| 4 | Gate | 1..100 | main | mod; pluck attack |
| 5 | Gate Mode | Normal, Keyed, Open | main | |
| 6 | Hold | on, off | main | mod; MIDI no longer retunes |
| 8 | Freq | 0..100 | main | mod; noise filter centre |
| 9 | Qfac | 0..100 | main | mod |
| 10 | Bright | 0..100 | main | mod; low = warmer decay |
| 11 | High Amt | -100..100 % | main | mod |
| 12 | Band Amt | -100..100 % | main | mod |
| 13 | Low Amt | -100..100 % | main | mod |
| 14 | In Amt | -100..100 % | main | mod; external input into the strings |
| 15 | Chorus | 0..100 | main | chorus amount |
| 16 | Speed | 0..100 | main | chorus sweep rate |
| 17 | Depth | 0..100 | main | 100 = about 300 ms sweep |
| 19 | Mix | 0..100 % | main | mod |
| 25-28 | V Decay, V Gate, V Level, V Bright | -100..100 | Expert | velocity scaling |
| 20-24 | K Decay, K Gate, K Level, K Bright, K Release | -100..100 | Expert | keyboard scaling; -12 Decay/Release = even, 12 Gate = natural |
| 29-34 | Note 1-6 | Cx..G9 | Expert | string tunings; MIDI sets them |
| 35-40 | Start 1-6 | 0..127 | Expert | from velocity |
| 41-44 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Normal: each note-on plucks a string, shaped by Decay and Release. Keyed: noise drives the string while the key is held, then Release; Decay is ignored. Open: strings always driven, MIDI only tunes them; Decay and Release ignored; loud.
- Voices are limited to six.
- Anomalies (checked, p. 94): #18 is not used; the note range is printed "Cx to G9".

## 119 Phaser (printed pages 96-98)

**Channels:** mono in (Left Input), stereo out.

**Signal flow:** input -> sum with feedback -> AP 1..AP 12 in series; AP 12 feeds back to the sum. One control (LFO, envelope follower or ADSR, by Sweep Mode) sets all twelve all-passes. Right Output = mix x AP 8 + (1-mix) x dry; Left Output = mix x AP 12 + (1-mix) x dry.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0 | Mix | 0..100 % | main | mod; 50 % = deepest notches at zero feedback |
| 1 | Feedback | -100..100 % | main | mod; 100 % = no dry into the loop, resonates |
| 2 | Sweep Rate | 0..100 % | main | mod; LFO mode only |
| 3 | Envelope Decay Rate | 0..100 % | main | mod; main page in envelope mode, Expert otherwise |
| 4 | ADSR Rate Scaler | 0..100 % | main | mod; scales attack, decay, release |
| 5 | Sweep Mode | 0 sweep, 1 envelope, 2 adsr | main | |
| 6 | Sweep Bottom | 0..100 % | main | mod; may exceed Top to invert |
| 7 | Sweep Top | 0..100 % | main | mod |
| 8 | ADSR Attack Rate | 0..100 % | Expert | mod |
| 9 | ADSR Decay Rate | 0..100 % | Expert | mod |
| 10 | ADSR Sustain Level | 0..100 % | Expert | mod |
| 11 | ADSR Release Rate | 0..100 % | Expert | mod |
| 12 | ADSR Attack Threshold | 0..100 % | Expert | mod |
| 13 | ADSR Release Threshold | 0..100 % | Expert | mod |
| 14 | ADSR Trigger | trigger | none | modulation only |
| 15 | Envelope Channel | 0 channel 1, 1 channel 2 | Expert | follow the phased signal or the other input |
| 16 | Envelope Decay Shape | 0 linear, 1 exponential | Expert | |
| 17-20 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |

- Envelope follower: instant rise, decay by #3.
- ADSR: attack adds rate x scaler up to the top, decay subtracts down to Sustain Level, sustain holds until the follower drops below Release Threshold, release subtracts to 0 or until the follower rises above Attack Threshold (back to attack). A trigger during attack continues the attack; during decay, sustain or release it restarts attack.

## 122 mod factory|one (printed pages 105-112)

**Channels:** set by patching: left and right input are sources, left out and right out destinations.

**Signal flow:** modules joined by patch cords: delay 1/2, filter 1/2 (state-variable), LFO 1/2, envelope 1/2 (envelope and ducker outputs), ampmod 1/2, mixer 1-4 (a and b inputs), modscale 1/2, modknob 1/2, noise. Modulation inputs run at a lower rate; audio patched into one aliases.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0-27 | patch destinations | one source each | patch | see below |
| 30, 31 | Knob 1, Knob 2 | 0..100.0 % | Mod knobs | mod; smoothed knob outputs |
| 32 | Mix | 0..100 % | main | mod |
| 33 | BPM | 30..200 beats/min | main | mod; tap 4 times on the BPM key |
| 34, 35 | Cutoff 1, 2 | 0..7000 Hz | Filters | |
| 36, 37 | Q Factor 1, 2 | 1..1000 | Filters | |
| 38, 39 | Type 1, 2 | lowpass, bandpass, highpass | Filters | |
| 40, 41 | Mod Amount 1, 2 | 0..7000 Hz | Filters | cutoff change at full modulation |
| 42, 43 | Delay 1, 2 | 0..700 ms (11000 with HS322, 32000 with HS395) | Delays | |
| 44, 45 | Delay 1 BPM, Delay 2 BPM | 0/24..96/24 beats | Delays | 24/24 = quarter note; 0 = tempo ignored |
| 46, 47 | Delay 1 Feedback, Delay 2 Feedback | -100..100 % | Delays | |
| 48, 49 | Loop 1, 2 | off, on | Delays | mod; blocks input, repeats |
| 50, 51 | Delay 1 Mod, Delay 2 Mod | -500.0..500.0 ms | Delays | delay change at full modulation |
| 52, 53 | LFO 1, 2 Frequency | 0.00..300.0 Hz | LFOs | mod; 0 for tempo only |
| 54, 55 | LFO 1, 2 BPM | 0/24..96/24 beats | LFOs | |
| 56, 57 | LFO 1, 2 Waveform | 13 waveforms | LFOs | below |
| 58, 59 | LFO 1, 2 Threshold | 0..-40 dB | LFOs | triggered waveforms only |
| 60, 61 | LFO 1, 2 Mod | 0..300.0 Hz | LFOs | frequency change at full input |
| 62, 63 | Env 1, 2 Attack | 0.0..1000.0 ms | Envelopes | |
| 64, 65 | Env 1, 2 Decay | 0.0..1000.0 ms | Envelopes | |
| 66, 67 | Threshold 1, 2 | 0..-40 dB | Envelopes | ducker threshold |
| 68, 69 | Ratio 1, 2 | 1.0:1..100.0:1 | Envelopes | ducker ratio |
| 70, 71 | AM 1, 2 Amount | -200..200 % | Amp mods | 100 % = silent at zero mod, unity at full; 200 % = +6 dB at full |
| 72, 73 | AM 1, 2 Offset | -200..200 % | Amp mods | gain at zero mod |
| 74-81 | Mix 1 A .. Mix 4 B Amount | -100..100 % | Mixers | mod; negative inverts |
| 82, 83 | Mod Scale 1, 2 | -100..100.0 % | Mod scalers | mod |
| 84-87 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |
| 88 | Prg Load Speed | slow, fast | Expert (patch) | fast does not clear delays and registers |

**Destinations #0-27:** left out, right out, mix1a in, mix1b in, mix2a in, mix2b in, mix3a in, mix3b in, mix4a in, mix4b in, am1 in, am1 mod, am2 in, am2 mod, dly 1 in, dly1 mod, dly 2 in, dly 2 mod, filt1 in, filt1 mod, filt2 in, filt2 mod, env1 in, env2 in, lfo1 in, lfo2 in, mdscl1 in, mdscl2 in.

**Sources:** zero, left input, right input, mixer 1-4, amp mod 1-2, delay 1-2, filter 1-2, ducker 1-2, envelope 1-2, lfo 1-2, knob 1-2, noise gen., fullscale, -fullscale, modscale 1-2 (26 sources).

**LFO waveforms:** sine, square, sawtooth, triangle, exponential sawtooth, exponential triangle (continuous); triggered sine, triggered saw, triggered triangle, triggered exponential saw, triggered exponential triangle (one cycle per audio trigger); toggle linear, toggle exponential (sweep up and down on alternate triggers). As transcribed (not checked), the text calls "the first 8" continuous, but six are listed.

- Ducker output is high and falls once its input passes Threshold.
- A Delay or LFO value works "in conjunction" with its BPM value; set the value to 0 for tempo alone.
- Anomalies (checked, p. 112): the sources are numbered #0-#24 with #2 used twice (right input and mixer 1). #28 and #29 are not used. The manual names the 32 s board HS395; the firmware's messages name the HS322 (23 s) and the HS396 (95 s).

## 123 mod factory|two (printed pages 113-121)

**Channels:** set by patching, as 122.

**Signal flow:** modules: delay 1/2 (each followed by a highcut lowpass, with mod and cutmod inputs), detune 1/2 (pitch shift by splicing), one LFO, one envelope, ampmod 1/2, mixer 1-4, modscale 1/2, one modknob, noise. Modulation inputs run at a lower rate, as 122.

| # | Name | Range and step | Page | Notes |
|---|---|---|---|---|
| 0-27 | patch destinations | one source each | patch | see below |
| 30 | Mod Knob | 0..100.0 % | main | mod |
| 31 | Mix | 0..100 % | main | mod |
| 32 | BPM | 30..200 beats/min | main | mod |
| 33, 34 | Detune 1, 2 | -100..100 cents | Detuners | |
| 35, 36 | Delay 1, 2 | 0..90 or 700 ms | Detuners | detuner delay memory |
| 37, 38 | BPM 1, 2 | 0/24..96/24 beats | Detuners | |
| 39, 40 | Mod Amount 1, 2 | -1200..1200 cents | Detuners | detune change at full modulation |
| 41, 42 | Fadelength 1, 2 | 1..1000 ms | Detuners | splice crossfade |
| 43, 44 | Splice Length 1, 2 | 1..700 ms | Detuners | |
| 47, 48 | Delay 1, 2 | 0..650 ms (11000 with HS322, 32000 with HS395) | Filtered delays | |
| 49, 50 | Delay 1, 2 BPM | 0/24..96/24 beats | Filtered delays | |
| 51, 52 | Delay 1, 2 Fdback | -100..100 % | Filtered delays | |
| 53, 54 | Highcut 1, 2 | 0..20000 Hz | Filtered delays | |
| 55, 56 | Loop 1, 2 | off, on | Filtered delays | mod |
| 57, 58 | Delay 1, 2 Mod | -500.0..500.0 ms | Filtered delays | |
| 59, 60 | Cut Mod 1, 2 | 0..20000 Hz | Filtered delays | cutoff change at full cutmod |
| 61 | LFO Frequency | 0.00..300.0 Hz | LFO | mod |
| 62 | LFO BPM | 0/24..96/24 beats | LFO | |
| 63 | LFO Waveform | 13 waveforms, as 122 | LFO | |
| 64 | LFO Threshold | 0..-40 dB | LFO | |
| 65 | LFO Mod | 0..300.0 Hz | LFO | |
| 66 | Env Attack Time | 0.0..1000.0 ms | Envelope | |
| 67 | Env Decay Time | 0.0..1000.0 ms | Envelope | |
| 68 | Threshold | 0..-40 dB | Envelope | |
| 69 | Ratio | 1.0:1..100.0:1 | Envelope | |
| 70-73 | AM 1, 2 Amount; AM 1, 2 Offset | -200..200 % | Amp mods | as 122 |
| 74-81 | Mix 1 A .. Mix 4 B Amount | -100..100 % | Mixers | mod |
| 82, 83 | Mod Scale 1, 2 | -100..100.0 % | Mod scalers | mod |
| 84-87 | Left In, Right In, Left Out, Right Out | -48..48 dB | levels | |
| 88 | Prg Load Speed | slow, fast | Expert (patch) | |

**Destinations #0-27:** left out, right out, mix1a in, mix1b in, mix2a in, mix2b in, mix3a in, mix3b in, mix4a in, mix4b in, am1 in, am1 mod, am2 in, am2 mod, dly 1 in, dly1 mod, dly1 ctmd, dly 2 in, dly2 mod, dly2ctmd, dtune1in, dtun1mod, dtune2in, dtun2mod, env in, lfo in, mdsc1 in, mdsc2 in.

**Sources #0-21:** zero, left input, right input, mixer 1-4, amp mod 1-2, delay 1-2, detune 1-2, ducker, envelope, lfo, mod knob, noise gen., fullscale, -fullscale, modscale 1-2.

- Longer splices glitch less but give a longer, less predictable delay; long fades give the smoothest result but flange.
- Anomalies (checked, p. 115): #45 and #46 are not used; #28 and #29 are not used. The standard delay maximum is 650 ms here, 700 ms in 122.

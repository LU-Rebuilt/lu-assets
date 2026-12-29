# FMOD's effects

`fmod_effects.h` makes the sound effects and tones of FMOD Ex 4.32.06, the client's version, without FMOD. A program gives it pieces of stereo sound and the settings of the effect, numbered and measured as `fev_effect_types()` has them.

The rules come from what the client's own library does to impulses, steps, ramps, tones and noise. Compared with it on noise and tones that were not used to find them (difference as a share of the sound's level):

| Effect | Difference |
|---|---|
| FMOD Delay | none |
| FMOD Lowpass, Highpass, IT Lowpass, Lowpass Simple, ParamEQ, Reverb, IT Echo, Echo | below 0.003 % |
| FMOD Distortion | 0.01 % |
| FMOD Pitch Shifter | 0.2 %, when it starts at the same moment |
| FMOD Tremolo | 0.3 % |
| FMOD Compressor, Normalize | 0.7 % |
| FMOD Flange, Chorus | 2 to 5 % of noise, where a sweep is a few hundredths of a frame off |

What is odd about them, and kept:

- The gain of ParamEQ counts twice: 2 makes the center four times as loud.
- The flange has no limit: what is louder than 1 comes out with the wrong sign.
- The sweeps of flange and chorus count in small numbers and get slower or faster over minutes.
- The pitch shifter ignores its overlap, makes the sound 1.5 times as loud and is late by its window.
- An oscillator's square and triangle sound an octave below their frequency.
- Swapping the sides of the IT echo does nothing.

`SFX Reverb` is not here: its rules are not known.

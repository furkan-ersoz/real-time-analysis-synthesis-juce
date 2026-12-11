# Real-Time Analysis/Synthesis (JUCE)

**RTAnalSynth** is my attempt to bring the models interface of
[**sms-tools**](https://github.com/MTG/sms-tools), created by **Xavier Serra** and the
Music Technology Group (MTG) at Universitat Pompeu Fabra, into **real time** using **JUCE**.

In the original sms-tools *models GUI* (`interface-models/`), you set parameters, press *Compute*,
look at the plots, and listen to the result. This project keeps the same models, parameters,
labels, and defaults. While the sound plays in a loop, every parameter change re-renders the
whole file in the background, so the spectrogram, the sinusoidal tracks, and the resynthesis
update while you turn a knob or a MIDI controller.

![Sine model on bendir.wav](docs/screenshots/model_sine.png)

> **This is an independent, unofficial project.** All of the analysis/synthesis algorithms,
> the parameter set, and the interface design come from Xavier Serra's sms-tools. My work is
> the C++ port of those algorithms and the real-time JUCE application around them. The project
> is not affiliated with or endorsed by MTG/UPF. If you want to learn Spectral Modeling
> Synthesis, start with the original
> [sms-tools](https://github.com/MTG/sms-tools) repository and Xavier Serra's
> *Audio Signal Processing for Music Applications* course.

---

## What it does

- **Models (same as sms-tools):** STFT, Sine, Harmonic, Stochastic, SPR, SPS, HPR, HPS.
- **Live re-rendering:** Parameter changes are throttled and coalesced (latest wins). The DSP
  runs on a worker thread, and the new result crossfades into the playing loop without
  interrupting it.
- **Spectrogram + tracks:** Uses sms-tools plot ranges. You can choose the background
  spectrogram (the ones the model produces), colormap, dB range, and maximum frequency, and turn
  on an "update sweep" that shows where the new result has arrived.
- **Mix:** Gains with mute/solo for sines, residual, and stochastic; dry/wet; A/B bypass; and a
  *difference* mode (input − resynthesis) to hear what the model misses.
- **Capture:** Opens a separate window with a frozen copy of the current spectrogram, its
  parameters, and the resynthesis exactly as it sounded at that moment, including the mix.
  You can open several captures and play each one to compare two settings side by side.
- **MIDI Learn:** Right-click any control. Supports absolute and relative-encoder modes, and
  includes an Arturia MiniLab profile.
- **Two analysis backends:** `smsPort`, my function-by-function C++ port of sms-tools 1.2 and
  the reference backend; and `Essentia`, Essentia's own SMS algorithms (Sine/SPR/SPS only), for
  comparison.
- **Formats:** Standalone (the main target), VST3, and AU on macOS.

## Relationship to sms-tools

The core DSP in [`core/`](core/) is a port of the Python and C code of sms-tools 1.2 (no JUCE
dependency). Each function names its sms-tools origin, for example
`sineModel.py::sineTracking` → `core/sms/SineModel.cpp`. The port is checked against the Python
reference with golden tests generated from sms-tools itself (`tools/gen_golden.py`).

- [`docs/learning-guide.md`](docs/learning-guide.md) maps every sms-tools function to its C++
  counterpart.
- [`docs/deviations.md`](docs/deviations.md) lists every place where the port intentionally
  differs from sms-tools, and why.
- [`SPEC.md`](SPEC.md) is the full specification. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)
  describes the real-time design.

The example sounds in [`resources/sounds`](resources/sounds) are the default sms-tools sounds by
Xavier Serra, from the freesound.org pack *xserra* (13038), licensed CC BY 4.0.

## Building

Third-party libraries are **not** included in this repository. Put them in the following
locations before configuring (exact versions are listed in
[`docs/DEPENDENCIES.md`](docs/DEPENDENCIES.md)):

| Library | Location | Notes |
|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | `libs/JUCE` | `git clone https://github.com/juce-framework/JUCE.git libs/JUCE` |
| [pocketfft](https://github.com/mreineck/pocketfft) (C++ header) | `core/third_party/pocketfft/pocketfft_hdronly.h` | `cpp` branch; the same FFT that `scipy.fft` uses |
| [Essentia](https://github.com/MTG/essentia) | static build in `libs/essentia/install` | optional: configure with `-DRTAS_WITH_ESSENTIA=OFF` to skip it |
| Eigen3 | pkg-config (e.g. `brew install eigen`) | needed by Essentia |
| [sms-tools](https://github.com/MTG/sms-tools) 1.2 | Python venv with `pip install sms-tools==1.2` | only for the golden tests (`-DSMS_PYTHON=/path/to/python`) |

```bash
cmake -S . -B build-dev -G Xcode            # add -DRTAS_WITH_ESSENTIA=OFF if you skip Essentia
cmake --build build-dev --config Debug
open build-dev/RTAnalSynth_artefacts/Debug/Standalone/RTAnalSynth.app
```

Tests (unit, golden comparison against sms-tools, real-time allocation guard, standalone smoke):

```bash
cd build-dev && ctest -C Debug
```

Configure with `-DRTAS_BUILD_TESTS=OFF` to build only the plugin and app, without the tests and offline tools.

## Releases

The [`Build & Release`](.github/workflows/release.yml) workflow builds AU, VST3 and Standalone for macOS (universal, ad-hoc signed, not notarized) and VST3 and Standalone for Windows (x64). Pushing a tag such as `v0.1.0` publishes a GitHub Release with the zipped binaries; running the workflow by hand only attaches them to the run. Release builds leave out the optional Essentia backend.

```bash
git tag v0.1.0 && git push origin v0.1.0
```

## Repository layout

```
Source/      JUCE app: processor, editor, player, render scheduler, UI (spectrogram, panels, capture)
core/        Pure C++17 port of sms-tools (dsp, sms models, parameters, MIDI mapping)
backends/    Optional Essentia backend
tests/       Catch2 unit + golden tests, real-time safety tests
tools/       Golden data generator, offline renderer, benchmark
docs/        Architecture, decisions, deviations, learning guide, screenshots
```

## Credits

- **sms-tools**: Xavier Serra and contributors, Music Technology Group, Universitat Pompeu Fabra.
  <https://github.com/MTG/sms-tools>. All models, algorithms, parameter definitions, and the
  original interface this project reproduces.
- **Essentia**: Music Technology Group, UPF.
- **JUCE**: Raw Material Software.
- **pocketfft**: Martin Reinecke (Max-Planck-Society).

## License

AGPLv3, the same license as sms-tools, Essentia, and the AGPL edition of JUCE. See [LICENSE](LICENSE).
The example sounds are CC BY 4.0 (Xavier Serra, freesound.org).

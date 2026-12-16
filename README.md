# SpiralWake 2.0

This whole project is a fun, vibe-coded experiment.

SpiralWake is a 3D galaxy simulator and a planar star-cluster sandbox for Windows. It runs on a single NVIDIA GPU. The original 2003 sources and settings remain in the repository.

Press **R** in the viewer to explore the disk in phase space, follow individual particles, or measure spiral structure and radial migration. The **Queue** tab runs reproducible experiments. Start with the [research guide](docs/research.md) or open the [interactive pilot report](docs/pilot.html) locally in a browser.

![OpenGL capture of the prograde flyby at 405 million years](docs/flyby.png)

The picture above comes from the simulation. The disk starts axisymmetric. A passing satellite pulls it into two winding arms. The blue-to-gold gradient represents projected density. No spiral geometry, prescribed arm motion or star textures are used.

## Try the experiment

Run `out\Release\SpiralWake.exe`. It opens the **Prograde flyby** with 150,000 gravitating stellar particles and two moving, smooth dark matter halos. The companion is dark. Watch from above and let the clock reach 300–450 Myr. Use **H** to hide the controls and **Space** to pause. The first run builds the initial conditions if they are missing.

- Choose **Retrograde flyby** and click **Run experiment** to reverse the encounter. Compare it with **Isolated galaxy** at the same time.
- Choose **Classic 2003** for the original four cluster populations and spin directions, **Cold collapse** for a near-stationary cloud, or **Galaxy collision** for two inclined disks.
- Choose **Cold disk** to encourage spontaneous instabilities. The timing and lifetime of structure depend on the disk temperature, halo and sampling noise.
- Explore 22 presets and 18 color modes. Shift-click a particle to track it. Use **View** for two perspectives on the same state or **Files** to compare two synchronized recordings.
- Enable **Live dark matter** to generate a responsive halo. The standard primary has one million stellar and four million halo particles. Use a single step per frame for these large runs. Dark matter is hidden by default.
- Open **Setup** to add components and edit the draft. Preview circles show characteristic radii and arrows show launch velocities. Changes apply on **Run experiment**. **Reset** restores the active configuration. In the planar sandbox every particle stays in the XY plane.
- Left-drag rotates, right-drag pans, and the wheel zooms. Left-drag also pans in planar mode. **F** fits the initial scene, **N** advances one step, **Esc** restores the controls. The steps-per-frame slider changes the number of fixed steps queued per update.
- **Files** saves and loads JSON setups and binary checkpoints. A checkpoint carries the scene, tick, positions, velocities, masses, component identifiers and moving halo state. Open one directly with `SpiralWake.exe path\to\run.swk` or drop it onto the EXE. Checkpoints resume paused. Earlier `.stars` checkpoints also open without conversion. The legacy DAT and INI formats are not imported.

## What happened in the pilot?

We used the same initial disk of 150,000 stellar particles, smooth halos and seed 2003 for three 500 Myr runs. The runner measured the outer two-arm amplitude A2 in the recentered disk plane every 5 Myr. The last two columns show the final local radial velocity dispersion and mean absolute change in guiding radius.

| Encounter | Peak A2 | Peak time (Myr) | Local σR (km/s) | Mean change in guiding radius (kpc) |
|---|---:|---:|---:|---:|
| Isolated | 0.0232 | 325 | 55.54 | 0.282 |
| Prograde | 0.4085 | 365 | 61.99 | 0.794 |
| Retrograde | 0.1103 | 490 | 62.37 | 0.498 |

The prograde passage produced a much stronger two-arm pattern and a larger change in guiding radius. The two flybys ended with similar local velocity dispersions. One realization cannot establish irreversible heating or permanent migration. The potential and the disk plane change during an encounter. See the [summary data](docs/pilot.csv) and [campaign definitions](experiments) for follow-up studies.

![Radial migration diagnostics during the prograde encounter at 400 Myr](docs/migration.png)

## Build

Install Visual Studio 2026 with Desktop development with C++, MSVC v145, Windows SDK and vcpkg. Install CUDA Toolkit 13.5 including its Visual Studio integration. The tested target is an RTX 5090 (sm_120). Windows must use a CUDA-capable NVIDIA adapter for the OpenGL 4.6 context.

From PowerShell 7 at the repository root run

```powershell
.\Bootstrap.ps1
```

The script clones [AGAMA](https://github.com/GalacticDynamics-Oxford/Agama) at the pinned revision under `third_party\Agama`, restores the manifest's pinned vcpkg ports, builds AGAMA separately for each CRT with MSVC and NMake, and builds the solution. To build only Release, use `-Configuration Release`. Source staging under `out` provides MSVC's malloc.h for AGAMA's alloca.h include. The upstream checkout stays clean. No Python installation is needed.

For subsequent development open [SpiralWake.slnx](SpiralWake.slnx), select x64 and set **SpiralWake** as the startup project. The host uses C++23 (`stdcpp23`, spelled `/std:c++23preview` on MSVC 14.51). CUDA uses C++20 because NVCC 13.5 rejects C++23 with that host. The viewer uses GLFW, GLEW, ImGui, ImPlot and the CUDA runtime. The viewer and the headless `SpiralWakeRunner.exe` share the simulation, analysis and HDF5 archive code. The separate `SpiralWakeInitialConditions.exe` uses AGAMA and GSL.

## Physics and interpretation

The 3D presets model collisionless stars and dark matter in open space. They omit gas, cooling, star formation, feedback and cosmological expansion. One stellar particle represents a population of stars. The default disk has 50 billion solar masses, a 3 kpc exponential scale length and a nominal 0.3 kpc vertical scale. One code unit of mass is 10 billion solar masses, length is 1 kpc and velocity is 207.386 km/s, making G approximately one. UI time is in millions of years.

AGAMA uses its native CPU precision to construct the galaxy before simulation. Five self-consistency iterations combine a quasi-isothermal disk with a Hernquist halo. The initial radial dispersion targets the chosen minimum Toomre Q using the epicyclic frequency of the combined potential. The achieved Q and scale height can differ from these inputs. The live halo distribution comes from Eddington inversion. Sampling excludes particles beyond 40 halo scale radii and normalizes the retained sample to the configured mass. The smooth mode includes the reaction of particles on each translating spherical halo and approximates halo–halo forces using the sum of their scale radii. It cannot model internal halo deformation or reproduce live-halo angular momentum exchange.

Generated models are cached by physical parameters, seed and halo mode in the executable's `cache` directory. Translation, orientation, rotation reversal and bulk velocity are applied after sampling. Save a checkpoint to preserve an exact realization when changing libraries or machines. New setup files can also be prepared from the command line with `SpiralWakeInitialConditions.exe scene.json cache` in the executable directory.

- CUDA gravity, integration and reductions use FP32. Centers of mass use local offsets, and compensated sums limit cancellation. The leapfrog step is kick–drift–kick. Changing playback speed leaves the integration interval alone.
- The default interval is 0.25 Myr. The compact cubic-spline kernel uses a Plummer-equivalent softening of 75 pc and becomes Newtonian beyond 210 pc. Reduce the interval for denser, more compact systems and check convergence.
- Auto selects tiled direct force summation through 32,768 bodies and the tree above that, based on measured crossover. Manual direct summation is limited to 65,536. The scene budget is 32 million particles, subject to memory. Only runs through 16 million have been benchmarked.
- The CUDA tree groups distant particles so that gravity from a whole group can be evaluated together. It uses 63-bit Morton keys, a CUB radix sort, compressed octree nodes, quadrupole moments and stackless traversal in Morton order. By default each target makes its own opening decision. Nearby sources and cells intersecting the softening region are opened. Smaller opening angles cost more and reduce force error. See the [numerical choices](docs/research.md#numerical-choices) for experimental alternatives and GPU sharing controls.
- **Analysis** shows changes since load, a radial rotation curve, radial velocity dispersion and azimuthal density modes 1–6 for the first stellar component in its original plane. Keep the disk first in the component list. The inner bar indicator is the coherent normalized m=2 amplitude inside 1.5 scale lengths. The other amplitude history averages magnitudes across annuli. A large signal can also be caused by a tidal distortion. Inspect the image along with the curves. Centering on all tagged stars becomes approximate after strong stripping.

## Verification

```powershell
.\Verify.ps1
.\Verify.ps1 -Configuration Debug
.\Verify.ps1 -Pilot
.\Verify.ps1 -Benchmark -Graphics
.\Verify.ps1 -Experiments
```

The quick checks compare forces, follow an unequal-mass circular binary, test duplicate positions and planar motion, validate synthetic disk signals, verify checkpoint and campaign recovery, expand every campaign and inspect the compiled device instructions for FP64. Use `-Pilot` to repeat the three runs above at 75% target duty and check isolated conservation. The other optional suites measure timing, exercise CUDA–OpenGL interop, compare flybys and rerun the isolated disk with half the timestep. Outputs go under the selected configuration. The graphics test uses a hidden 1920×1080 window and can take a while at 16 million bodies.

Reproduce the example and save a checkpoint from the repository root with

```powershell
Start-Process .\out\Release\SpiralWake.exe -Wait -WindowStyle Hidden -ArgumentList '--capture 1 1620 out/Release/Flyby.bmp gui out/Release/Flyby.swk'
```

The first number is a zero-based preset index in GUI order. The second is the number of integration steps. Omit the final two arguments for a clean visualization without controls.

### Original reference runs on the RTX 5090

These earlier measurements use the whole tagged disk center, the initial disk plane and a 25 Myr sampling interval. The pilot above uses a shrinking aperture and a moving disk plane, so its amplitudes and peak times can differ.

The validation runs used CUDA 13.5 and Visual Studio 2026. Debug and Release passed the binary orbit, force comparison, conservation, checkpoint and device instruction checks. Across the three small direct-versus-tree tests, the largest median error was 0.080% and the largest 99th-percentile error was 0.957%.

In the [prograde run](docs/prograde.csv) the outer two-fold amplitude peaked at 0.426 around 325 Myr. The [retrograde run](docs/retrograde.csv) peaked at 0.100 through 500 Myr. The [isolated disk](docs/isolated.csv) remained below 0.028 over 800 Myr. These runs used 150,000 stellar particles and smooth halos. At 800 Myr the stellar RMS height was 0.477 kpc at both the default and [half timestep](docs/half-step.csv), with radial dispersions of 55.68 and 55.67 km/s. The [five-million-body live test](docs/live.csv) ran for just 12 Myr, so it establishes short-term stability only.

The [physics benchmark](docs/physics.csv) and [render measurements](docs/render.txt) use a uniform sphere and include up to 16 million bodies. The GPU may have been shared with other work. Treat these timings as examples. Physics and rendering are scheduled separately. A high frame rate can include repeated draws of the last completed physics state.

## Research behind the experiments

- [Fujii et al.](https://arxiv.org/abs/1006.1228) describe resolution and the survival of spiral structure in stellar disks.
- [Kwak et al.](https://arxiv.org/abs/2511.21805) compare disk stability, resolution and the effect of live halos on multiple spiral modes.
- [Kodama et al.](https://arxiv.org/abs/2603.12584) motivate the matched flyby experiments. Our orbit and mass model are illustrative and differ from their simulations.
- [AGAMA equilibrium modeling](https://academic.oup.com/mnras/article/547/2/stag363/8494948), [GPU tree gravity](https://arxiv.org/abs/1106.1900) and [GADGET-4 softening](https://wwwmpa.mpa-garching.mpg.de/gadget4/05_parameterfile.html) informed the numerical design.

## License

SpiralWake is available under the [MIT License](LICENSE). Third-party code retains its own license terms. See [AGAMA's license](https://github.com/GalacticDynamics-Oxford/Agama/blob/master/LICENSE), the vcpkg package copyright files and the notice in the original [MersenneTwister.h](StarsConsole/MersenneTwister.h).

# SpiralWake research guide

[Open the illustrated manual (PDF)](SpiralWake.pdf) · [LaTeX source](latex/SpiralWake.tex) · [Interactive pilot report](pilot.html)

| Start here | Pages | LaTeX source |
| --- | --- | --- |
| Run a flyby and use the viewer | 3–7 | [First run](latex/first-run.tex) · [Viewer](latex/viewer.tex) |
| Understand the disk model | 8–9 | [Galactic dynamics](latex/dynamics.tex) |
| Choose a preset and measure the disk | 16–22 | [Initial conditions](latex/models.tex) · [Diagnostics](latex/diagnostics.tex) |
| Plan a campaign and interpret the pilot | 23–30 | [Campaigns](latex/campaigns.tex) · [Validation](latex/validation.tex) |
| Look up commands, file formats and units | 31–36 | [Commands](latex/reference.tex) · [Archives](latex/archives.tex) |
| Check limitations and troubleshoot | 37–39 | [Limits](latex/limits.tex) · [Bibliography](latex/references.bib) |

## Numerical choices

[Chapters 5 and 6, pages 10–15](SpiralWake.pdf#page=10) cover the force law, tree walk, integrator, GPU memory and duty cycle. Their sources are [Numerical methods](latex/numerics.tex) and [CUDA and OpenGL](latex/gpu.tex).

## Build the manual

Run `.\Build-Docs.ps1 -Clean` from the repository root in PowerShell 7 with MiKTeX's `pdflatex` and `bibtex` on PATH. The [build script](../Build-Docs.ps1) writes the PDF here and keeps intermediate files under `out/manual`. The manual uses Latin Modern, AMS math and symbols, graphicx, xcolor, tabularx, listings, PGFPlots and hyperref. The plots read the archived CSV files directly. No simulator build or GPU is required.

# Unmanned-Surface-Vehicle---Capstone

Final year project: a low-cost unmanned surface vessel (drone boat) for bathymetric mapping of Hadero Lake (Habib University).

## What is here

| Path | What it is | Author |
|---|---|---|
| `proposal/USV_Hadero-Lake-Bathymetry_Proposal.pdf` | The project proposal, "An Unmanned Surface Vehicle for Bathymetric Mapping of Hadero Lake" | Project team |
| `Tehniyat_Firmware_STM32-Compass/` | STM32 code for the compass (heading) | Tehniyat |
| `Tehniyat_Firmware_STM32-GPS-Compass/` | STM32 code for GPS and both compasses, with the live dashboard | Tehniyat |
| `Tehniyat_Literature-Review_Kalff-Lake-Morphometry_Ullah2014-USV/` | Literature review by Tehniyat | Tehniyat |
| `Tehniyat_Literature-Review_Kalff-Lake-Morphometry_Ullah2014-USV/Tehniyat_LitReview_Kalff-Lake-Morphometry_Ullah2014-USV_Read-Analyse-Propose.tex` | LaTeX source of the review | Tehniyat |
| `Tehniyat_Literature-Review_Kalff-Lake-Morphometry_Ullah2014-USV/Tehniyat_LitReview_Kalff-Lake-Morphometry_Ullah2014-USV_Read-Analyse-Propose.pdf` | Compiled PDF of the review | Tehniyat |

### Tehniyat's literature review

Follows the supervisor's steps (Read / Analyse / Propose), plus a "My view" section on Tehniyat's own task: navigation (GPS, compass) and dissolved-oxygen sensing. Papers covered:

- [2] Kalff, *Limnology*, Ch. 7 (lake morphometry: depth, area, volume, bathymetric maps)
- [13] Ullah & Abdullah (2014), unmanned surface vehicle paper

## How to compile the review

The `.tex` file is self-contained (diagrams are drawn with TikZ, no image files needed).
With a TeX distribution installed (TeX Live or MiKTeX):

```bash
cd Tehniyat_Literature-Review_Kalff-Lake-Morphometry_Ullah2014-USV
pdflatex Tehniyat_LitReview_Kalff-Lake-Morphometry_Ullah2014-USV_Read-Analyse-Propose.tex
pdflatex Tehniyat_LitReview_Kalff-Lake-Morphometry_Ullah2014-USV_Read-Analyse-Propose.tex   # second run fixes cross-references
```

On Overleaf: upload the `.tex` file and press Recompile (compiler: pdfLaTeX).

## Naming files

Other team members: please name your work the same way, `YourName_Type_Topic`, so everyone can tell who wrote what at a glance.

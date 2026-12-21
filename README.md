# Unmanned-Surface-Vehicle---Capstone

Final year project: a low-cost unmanned surface vessel (drone boat) for bathymetric mapping of Hadero Lake (Habib University).

## What is here

- `proposal/usv_hadero_lake_proposal.pdf` – the project proposal, "An Unmanned Surface Vehicle for Bathymetric Mapping of Hadero Lake".
- `reading-notes/hadero_reading_notes.tex` – LaTeX source of my reading notes (Read / Analyse / Propose, plus "My view") on:
  - [2] Kalff, *Limnology*, Ch. 7 (lake morphometry)
  - [13] Ullah & Abdullah (2014), USV paper
- `reading-notes/hadero_reading_notes.pdf` – the compiled notes.

## How to compile the notes

The `.tex` file is self-contained (diagrams are drawn with TikZ, no image files needed).
With a TeX distribution installed (TeX Live or MiKTeX):

```bash
cd reading-notes
pdflatex hadero_reading_notes.tex
pdflatex hadero_reading_notes.tex   # second run fixes cross-references
```

On Overleaf: upload the `.tex` file and press Recompile (compiler: pdfLaTeX).

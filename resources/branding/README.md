# Branding

- `social-card.png`: GitHub's social preview for the repository (1280×640), as
  uploaded under Settings → Social preview.

The app icon's vector source is `../icons/mdv.svg`. `scripts/make-icons.sh`
renders `mdv.png` and `mdv.ico` from it, and `scripts/msix/make-assets.sh` the
Store logos. It needs no clipping, so Qt's SVG renderer draws it too.

# Branding

- `social-card.png`: GitHub's social preview for the repository (1280×640), as
  uploaded under Settings → Social preview.
- `store/`: Microsoft Store listing images for Partner Center → Store
  listing → Store logos, rendered from the app icon:
  - `box-art-2160x2160.png`, `box-art-1080x1080.png`: 1:1 box art
  - `poster-1440x2160.png`, `poster-720x1080.png`: 9:16 poster art (Xbox)
  - `tile-300x300.png`, `tile-150x150.png`, `tile-71x71.png`: the optional
    Store display images; without them the Store uses the package's logos

The app icon's vector source is `../icons/mdv.svg`. `scripts/make-icons.sh`
renders `mdv.png` and `mdv.ico` from it, and `scripts/msix/make-assets.sh` the
Store logos. It needs no clipping, so Qt's SVG renderer draws it too.

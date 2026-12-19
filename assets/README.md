Files for the VPK:

- `sce_sys/` — LiveArea files, packed into the VPK. All PNGs must be 8-bit
  palette and opaque, or the Vita rejects the package.
  - `icon0.png` — 128x128 bubble icon (copy of `assets/icon0.png`).
  - `pic0.png` — 960x544 picture in the LiveArea.
  - `livearea/contents/bg0.png` — 840x500 background.
  - `livearea/contents/startup.png` — 280x158 startup image.
  - `livearea/contents/template.xml` — LiveArea layout.
- `cacert.pem` — CA bundle for libcurl, installed as `app0:/cacert.pem`.
  Without it the client disables TLS verification (debug only).

Make the images again (after changing colours or sizes):

```sh
python scripts/gen_livearea.py
cp assets/icon0.png assets/sce_sys/icon0.png
```

Get the CA bundle:

```sh
curl -L https://curl.se/ca/cacert.pem -o assets/cacert.pem
```

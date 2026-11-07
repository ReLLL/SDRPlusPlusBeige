# Beige RF app icon

Read when: changing app artwork, icon sizes or macOS packaging.

The icon uses a sculpted graphite and copper RF antenna with two wave arcs on each side, on a warm beige ceramic tile. Its transparent margins and simple silhouette are intended for macOS Dock and Finder sizes. No lettering is baked into the icon.

## Assets

- `beige-rf-3d.png`: 1024 x 1024 RGBA master.
- `../../root/res/icons/sdrpp.macos.png`: identical master used by the macOS ICNS packager.
- `../../root/res/icons/sdrpp.png`: 512 x 512 runtime logo.
- `../../root/res/icons/sdrpp.ico`: 16, 24, 32, 48, 64, 128 and 256 px representations for Windows branding; no Windows application build is claimed.

Created with the built-in image generation tool, then refined with the same tool. The selected 1254 px output was exported through imgsanitize's metadata preset at the required sizes, preserving the entire frame and alpha. No crop or generative reconstruction was applied during export. The original generated images remain outside the repository. Packaging creates `sdrpp.icns` through the existing macOS iconset/iconutil pipeline.

The normal Beige profile may use custom band-plan resources. Installation updates only the three named icon files in that private resource directory, with backups; it must preserve band plans, theme, plugins and receiver preferences. Never replace the resource directory wholesale or alter Brown's app.

## Original generation prompt

Use case: stylized-concept. Asset type: final macOS application icon for SDR++ Beige, a ham-radio and software-defined-radio receiver. Create ONE polished 3D icon, square 1024 by 1024 composition. A warm light BEIGE ceramic rounded-square tile, subtle beveled edges, fills about 84 percent of the canvas, centered with transparent space outside its silhouette. On the tile, a bold sculptural RF antenna emblem: a vertical mast with a rounded tip and a small grounded pedestal, flanked symmetrically by two substantial curved radio-wave arcs on each side. Think of a real RF/ham antenna circuit symbol made into an elegant machined object, not a generic Wi-Fi fan. The emblem is dark graphite metal with warm copper bevels and restrained brushed-copper highlights, raised distinctly above the beige surface. Nearly front-facing, slight three-dimensional depth, soft studio light from upper left, realistic ambient contact shadows. Beautiful tactile materials, restrained and precise engineering character. Large, simple, unmistakable silhouette that remains clear at 32 and 48 pixels. Beige background is the dominant color. No text, letters, numbers, logos, little buttons, screen, photographic equipment, extra objects, borders, or mockup scene. Preserve the entire tile and soft shadow within the canvas. Actual transparent pixels outside the rounded beige tile.

## Refinement prompt

Refine this exact macOS application icon, preserving the beige ceramic rounded-square tile and the copper/graphite 3D antenna and wave emblem. Clean up the alpha silhouette completely: remove every detached white fleck, particle, scratch, stray colored fringe and irregular patch outside the tile, especially above its top edge. Outside the smooth rounded-square tile and its very subtle soft shadow, use only completely transparent empty pixels. The tile's outer contour must be an immaculate smooth rounded square. Keep the artwork centered and make the full tile including shadow fit within 84 percent of a square canvas, leaving uniform generous transparent margins on all four sides. Preserve the design, colors, lighting and symbol proportions. One final app icon, no added text, no new details, no surrounding scene.

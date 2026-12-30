# R4fly.app and the Quick Look preview of the models

The application of macOS. Its Quick Look extension shows a model in the Quick Look panel of the Finder. It does not make thumbnails.

| Format | Files |
| --- | --- |
| OpenFlight | `.flt` |
| Open Inventor | `.iv` |
| SuperViewer | `.sv` |
| Designer's Workbench | `.dwb` |
| YAODL | `.ydl` |
| Line drawings of IRIS Performer | `.gset` |
| IRIS Performer | `.pfb` |
| Softimage 3D (binary) | `.hrc` |
| Wavefront OBJ | `.obj` |
| With Assimp (`R4_WITH_ASSIMP`): 3D Studio, FBX, COLLADA, LightWave, AC3D, Quake II, DXF, STL, PLY | `.3ds`, `.fbx`, `.dae`, `.lwo`, `.ac`, `.md2`, `.dxf`, `.stl`, `.ply` |

macOS gives `.pfb` to the PostScript Type 1 fonts. The extension uses this type and does not declare a different one. Thus, the Finder calls a Performer model a font, and a real `.pfb` font has no preview from this extension.

macOS also has its own types for `.obj`, `.stl`, `.ply`, `.fbx` and `.dae`. The extension uses these types. If macOS has its own preview for a type, macOS selects the preview that it shows.

The extension `.ac` is also the one of the files of Autoconf (`configure.ac`). These files have no preview from this extension.

macOS gives `.bin` to the MacBinary archives. The preview does not include them.

To add a format, declare its type in `Host-Info.plist.in` and add the type to `QLSupportedContentTypes` in `Preview-Info.plist.in`.

## Build

```
cmake --preset macos -B out/build/quicklook -DR4_BUILD_MAC_APP=ON
cmake --build out/build/quicklook -j
```

The result is `out/build/quicklook/apps/quicklook/R4fly.app`: the viewer r4fly and the Quick Look extension. Its signature is for this machine only. Set `R4_MAC_APP_IDENTITY` to use a certificate.

## Install

1. Copy `R4fly.app` into the `Applications` folder.
2. Open it one time. macOS finds the extension.
3. Select a model in the Finder and press the space bar for the preview, or double-click it to open it in r4fly.

R4fly.app is the default application for the formats of the table, but not for `.pfb`, `.obj`, `.stl`, `.ply`, `.fbx`, `.dae`, `.dxf` and `.ac`. For these formats, `.glb` and the others, use **Open With** in the Finder.

### The preview of the `.obj`, `.stl` and `.ply` files

macOS has an extension for the same types: `com.apple.HydraQLPreviewExtension`. The Finder shows the preview of Apple while this extension is enabled (macOS 27.2). To select the extension of R4fly is not sufficient. Disable the extension of Apple:

```
pluginkit -e ignore -i com.apple.HydraQLPreviewExtension
qlmanage -r
killall Finder
```

The extension of Apple is also for `.usd`, `.abc` and MaterialX. The preview of these files can change or stop. To enable the extension of Apple again, use `pluginkit -e default -i com.apple.HydraQLPreviewExtension`.

The button **Open with** of the preview panel uses the default application of the file, not the preview.

## Controls of the preview

| Gesture | Function |
| --- | --- |
| Drag | Turn |
| Shift + drag, right drag | Pan |
| Wheel, two fingers, pinch | Move nearer or farther |
| Double click | Go back to the first view |

## Design

- The extension draws into a render target and puts the pixels in a layer. It does not use an OpenGL view.
- A model can name other files: its textures and its external references. The sandbox of an extension gives access only to the file of the preview. The entitlement `temporary-exception.files.absolute-path.read-only` gives read access to the other files. The App Store does not usually accept this entitlement.
- The line at the bottom of the preview tells you if the extension cannot read the folder of the model.

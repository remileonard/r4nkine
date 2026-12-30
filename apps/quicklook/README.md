# The Quick Look preview of the OpenFlight models

A prototype for macOS. It shows a `.flt` file in the Quick Look panel of the Finder. It does not make thumbnails.

## Build

```
cmake --preset macos -B out/build/quicklook -DR4_BUILD_QUICKLOOK=ON -DR4_BUILD_APPS=OFF
cmake --build out/build/quicklook -j
```

The result is `out/build/quicklook/apps/quicklook/R4QuickLook.app`. Its signature is for this machine only. Set `R4_QUICKLOOK_IDENTITY` to use a certificate.

## Install

1. Copy `R4QuickLook.app` into the `Applications` folder.
2. Open it one time. macOS finds the extension.
3. Select a `.flt` file in the Finder and press the space bar.

## Controls

| Gesture | Function |
| --- | --- |
| Drag | Turn |
| Shift + drag, right drag | Pan |
| Wheel, two fingers, pinch | Move nearer or farther |
| Double click | Go back to the first view |

## Design

- The extension draws into a render target and puts the pixels in a layer. It does not use an OpenGL view.
- A `.flt` file names other files: its textures and its external references. The sandbox of an extension gives access only to the file of the preview. The entitlement `temporary-exception.files.absolute-path.read-only` gives read access to the other files. The App Store does not usually accept this entitlement.
- The line at the bottom of the preview tells you if the extension cannot read the folder of the model.

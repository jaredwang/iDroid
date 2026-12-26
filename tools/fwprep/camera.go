// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"

	"github.com/blacktop/go-plist"
)

type cameraLens struct {
	Width, Height                       int
	MaxFrameRate                        int
	PixelSize, FocalLength, LensFNumber *float64
	HasAutoFocus                        *bool
}

func lensMaxFrameRate(rate int) int {
	if rate >= 60 {
		return 60
	}
	return 30
}

// The phone's capture profile (board D27). The guest provider reads this path on every device.
const cameraProfile = "System/Library/PrivateFrameworks/CMCapture.framework/D27/AVCaptureSession.plist"

// The iPad's (iPad14,1, board J310), which CMCapture itself reads there.
const padCameraProfile = "System/Library/PrivateFrameworks/CMCapture.framework/J310/AVCaptureSession.plist"

// The lens names the app's inventory uses, and what the guest provider makes of each: the stream
// byte its open of the kernel's device sends the app (iDroidStream) and the Fig port type its
// stream answers (iDroidPortType). "Back Ultra Wide Camera" is the back camera at its widest zoom
// ratio (the app's CameraLink.widestZoom); its D27 device is the profile's ultra wide one.
const ultraWideCamera = "Back Ultra Wide Camera"

// An iPad's only front camera (Center Stage), which becomes the "Front Camera".
const padFrontCamera = "Front Ultra Wide Camera"

var cameraLensKinds = map[string]struct {
	stream int
	port   string
}{
	"Back Camera":   {5, "PortTypeBack"},
	ultraWideCamera: {6, "PortTypeBackSuperWide"},
	"Front Camera":  {7, "PortTypeFront"},
}

// profileLensName is the inventory's name of the D27 profile device `unique`, or "" for none: the
// wide lenses by their own names, and the ultra wide one by any name that says so.
func profileLensName(unique string) string {
	switch unique {
	case "Back Camera", "Front Camera", ultraWideCamera:
		return unique
	}
	folded := strings.ToLower(strings.ReplaceAll(unique, " ", ""))
	if strings.HasPrefix(folded, "back") && (strings.Contains(folded, "ultrawide") || strings.Contains(folded, "superwide")) &&
		!strings.Contains(folded, "dual") && !strings.Contains(folded, "triple") {
		return ultraWideCamera
	}
	return ""
}

// findCameraProfile locates the board's AVCaptureSession.plist under CMCapture.framework,
// the one CMCapture itself reads. D27's is the last choice: any other board's root has one there
// too, the copy cameraCmd makes for the guest provider.
func findCameraProfile(root string) string {
	if p := filepath.Join(root, padCameraProfile); fileExists(p) {
		return p
	}
	pattern := filepath.Join(root, "System/Library/PrivateFrameworks/CMCapture.framework/*/AVCaptureSession.plist")
	matches, _ := filepath.Glob(pattern)
	sort.Strings(matches)
	for _, m := range matches {
		if board := filepath.Base(filepath.Dir(m)); board == "iOS" || board == "D27" {
			continue
		}
		return m
	}
	return filepath.Join(root, cameraProfile)
}

func cameraCmd(args []string) error {
	withMic := len(args) == 4 && args[3] == "-microphone"
	if len(args) != 3 && !withMic {
		return fmt.Errorf("camera needs ROOT PROVIDER CAPABILITIES.json [-microphone]")
	}
	var lenses map[string]cameraLens
	inventory, err := os.ReadFile(args[2])
	if err != nil {
		return err
	}
	if err := json.Unmarshal(inventory, &lenses); err != nil {
		return err
	}
	for name, lens := range lenses {
		if _, known := cameraLensKinds[name]; !known || lens.Width <= 0 || lens.Height <= 0 ||
			lens.Width > 4096 || lens.Height > 4096 || lens.Width*lens.Height > 4096*3072 || (lens.Width|lens.Height)&1 != 0 {
			return fmt.Errorf("unsupported camera %q geometry %dx%d", name, lens.Width, lens.Height)
		}
	}
	root := args[0]
	// Non-D27 roots (e.g. iPad J310, foldable V68) keep their own board profile and also
	// write the D27 copy that guest/camera reads.
	path := findCameraProfile(root)
	original := path + ".idroid-original"
	source, err := os.ReadFile(original)
	if os.IsNotExist(err) {
		source, err = os.ReadFile(path)
		if err == nil {
			err = writeFileAtomic(original, source)
		}
	}
	if err != nil {
		return err
	}
	profile, err := configureCameraProfile(source, lenses, withMic)
	if err != nil {
		return err
	}
	module, err := os.ReadFile(args[1])
	if err != nil {
		return err
	}
	if len(module) == 0 {
		return fmt.Errorf("empty camera provider")
	}
	target := filepath.Join(root, "System/Library/MediaCapture/ISP.mediacapture")
	if err = os.MkdirAll(filepath.Dir(target), 0755); err != nil {
		return err
	}
	if err = writeCameraFile(target, module); err != nil {
		return err
	}
	if err = writeCameraFile(path, profile); err != nil {
		return err
	}
	if provided := filepath.Join(root, cameraProfile); provided != path {
		if err = os.MkdirAll(filepath.Dir(provided), 0755); err != nil {
			return err
		}
		if err = writeCameraFile(provided, profile); err != nil {
			return err
		}
		// An earlier fwprep took this copy for the board's own from the second boot on.
		if err = os.Remove(provided + ".idroid-original"); err != nil && !os.IsNotExist(err) {
			return err
		}
	}
	if err = defaultCameraEncoding(root); err != nil {
		return err
	}
	// An iPhone guest selects robust panorama without a working robust processor.
	// Its high-resolution result then lacks CropRect and Camera crashes on stop.
	// Use the standard assembler for the bridged stream.
	if path != filepath.Join(root, padCameraProfile) && lenses["Back Camera"].Width > 0 {
		if err = seedCameraPreference(root, "com.apple.act.plist", "robustPano.enable", false); err != nil {
			return err
		}
	}
	return publishCameraServices(filepath.Join(root, registryDir, registryFile))
}

func configureCameraProfile(source []byte, lenses map[string]cameraLens, withMic bool) ([]byte, error) {
	var profile map[string]any
	if _, err := plist.Unmarshal(source, &profile); err != nil {
		return nil, err
	}
	devices, _ := profile["AVCaptureDevices"].([]any)
	var active []any
	var microphone map[string]any
	seen := map[string]bool{}
	// The back camera's preset names, which lenses without their own presets take.
	backPresets := map[string]any{}
	hasFront, hasOuterFront := false, false
	for _, entry := range devices {
		device, _ := entry.(map[string]any)
		switch unique, _ := device["uniqueName"].(string); unique {
		case "Microphone":
			microphone = device
		case "Back Camera":
			multi, _ := device["MultiStream"].(map[string]any)
			backPresets, _ = multi["AVCaptureSessionPresets"].(map[string]any)
		case "Front Camera":
			hasFront = true
		case "Outer Wide Camera":
			hasOuterFront = true
		}
	}
	for _, entry := range devices {
		device, _ := entry.(map[string]any)
		unique, _ := device["uniqueName"].(string)
		name := profileLensName(unique)
		if !hasFront && (unique == padFrontCamera || unique == "Outer Wide Camera" ||
			(unique == "Inner Wide Camera" && !hasOuterFront)) {
			// Presented as the phone's front camera: under a board-specific front name (iPad's
			// Center Stage or foldable's outer/inner selfie lens), iOS would not open it as Front Camera.
			name = "Front Camera"
			device["uniqueName"] = name
			delete(device, "geometricDistortionCorrection")
			delete(device, "GeometricDistortionCorrectionExpandsImageDimensions")
		}
		lens, ok := lenses[name]
		if !ok || seen[name] {
			continue
		}
		seen[name] = true
		multi, _ := device["MultiStream"].(map[string]any)
		presets, _ := multi["AVCaptureSessionPresets"].(map[string]any)
		if len(presets) == 0 && (name == ultraWideCamera || name == "Front Camera") && len(backPresets) > 0 {
			// Some board profiles leave ultra wide or foldable front devices without their own
			// presets: inherit the back camera's preset names, each set to this lens's format.
			presets = map[string]any{}
			for p := range backPresets {
				presets[p] = map[string]any{}
			}
		}
		if len(presets) == 0 {
			if name == ultraWideCamera { // optional: only this lens is left out
				fmt.Fprintf(os.Stderr, "camera: %s has no session presets; left out\n", name)
				delete(seen, name)
				continue
			}
			return nil, fmt.Errorf("%s has no session presets", name)
		}
		format := fmt.Sprintf("%dx%d", lens.Width, lens.Height)
		maxFPS := lensMaxFrameRate(lens.MaxFrameRate)
		video := format
		formats := map[string]any{"Common": map[string]any{}, format: map[string]any{
			"Width": lens.Width, "Height": lens.Height, "CaptureStreamFormat": format, "MaxFrameRateOverride": 30}}
		if lens.Width >= 1280 && lens.Height >= 720 {
			video = "720p30"
			formats[video] = map[string]any{"Width": 1280, "Height": 720, "CaptureStreamFormat": format, "MaxFrameRateOverride": maxFPS}
		}
		for p := range presets {
			if p == "Common" {
				continue
			}
			f := video
			presetMaxFPS := 30
			if strings.Contains(p, "Photo") {
				f = format
			} else {
				// Keep the physical stream across resolution changes, but give
				// each explicit preset its own output geometry (#2658, #3452).
				for _, size := range [][2]int{{640, 480}, {1920, 1080}, {3840, 2160}} {
					w, h := size[0], size[1]
					key := fmt.Sprintf("%dx%d", w, h)
					if strings.HasSuffix(p, key) && lens.Width >= w && lens.Height >= h {
						f = key
						formats[f] = map[string]any{"Width": w, "Height": h, "CaptureStreamFormat": format, "MaxFrameRateOverride": maxFPS}
						break
					}
				}
				if p == "AVCaptureSessionPresetHigh60" {
					presetMaxFPS = maxFPS
				}
			}
			presets[p] = map[string]any{"DeviceFormat": f, "MinFrameRate": 15, "MaxFrameRate": presetMaxFPS}
		}
		// ARKit world tracking selects a 4:3 MultiCam-capable back-camera format
		// (1920x1440 or 1440x1080 at 30 fps) from AVCaptureDeviceFormats.
		if name == "Back Camera" {
			for _, size := range [][2]int{{1920, 1440}, {1440, 1080}} {
				w, h := size[0], size[1]
				if lens.Width < w || lens.Height < h {
					continue
				}
				key := fmt.Sprintf("%dx%d", w, h)
				if existing, ok := formats[key].(map[string]any); ok {
					existing["MultiCamSupported"] = true
				} else {
					formats[key] = map[string]any{
						"Width":                w,
						"Height":               h,
						"CaptureStreamFormat":  format,
						"MaxFrameRateOverride": 30,
						"MultiCamSupported":    true,
					}
				}
			}
		}
		if _, ok := device["visionDataDeliverySupported"]; ok {
			device["visionDataDeliverySupported"] = false
		}
		device["stillImageNoiseReductionAndFusionScheme"] = 0
		delete(device, "deviceInfoBase")
		if _, ok := device["mediaType"]; !ok {
			device["mediaType"] = "vide"
		}
		for _, k := range []string{
			"quadraQSubProcessingSupported",
			"ispMBNRSupported",
			"sphereModeStillActivePreviewSupported",
			"TNRMachineLearningImageRegistrationSupported",
			"geometricDistortionCorrectionForSmartCropEnabled",
		} {
			delete(device, k)
		}
		device["MultiStream"] = map[string]any{"AVCaptureSessionPresets": presets, "AVCaptureDeviceFormats": formats,
			"FigCaptureStreamFormats": map[string]any{format: map[string]any{"SensorWidth": lens.Width, "SensorHeight": lens.Height, "MaxFrameRate": maxFPS}}}
		if lens.HasAutoFocus != nil {
			device["hasAutoFocus"] = *lens.HasAutoFocus
			if !*lens.HasAutoFocus {
				device["smoothAutoFocusSupported"] = false
			}
		}
		props := map[string]any{}
		for key, value := range map[string]*float64{"PixelSize": lens.PixelSize, "FocalLength": lens.FocalLength, "LensFNumber": lens.LensFNumber} {
			if value != nil {
				props[key] = *value
			}
		}
		device["iDroidLensProperties"] = props
		kind := cameraLensKinds[name]
		device["iDroidStream"] = kind.stream
		device["iDroidPortType"] = kind.port
		active = append(active, device)
	}
	// The ultra wide lens is optional: a profile without its device keeps the other two.
	want := len(lenses)
	if _, wide := lenses[ultraWideCamera]; wide && !seen[ultraWideCamera] {
		fmt.Fprintf(os.Stderr, "camera: the profile has no ultra wide device; %s left out\n", ultraWideCamera)
		want--
	}
	if len(active) == 0 || len(active) != want {
		return nil, fmt.Errorf("no matching profile for the available lenses")
	}
	// Camera needs the firmware audio presets to create its AVCaptureDeviceInput.
	// With no HAL input, advertising it stalls video capture at audio session startup.
	if withMic && microphone != nil {
		active = append(active, microphone)
	}
	profile["AVCaptureDevices"] = active
	// Trim the firmware's large initial camera memory pools and turn off Apple-ISP/Neural
	// effects (Portrait blur/lighting, SemanticRendering, SoftISP, SmartCamera) that the
	// Camera2 NV12 passthrough never uses, so cameracaptured fits alongside iOS on 8 GB
	// phones without pinning hundreds of megabytes or prewarming unused compute shaders.
	if common, ok := profile["AVCaptureDeviceCommonSettings"].(map[string]any); ok {
		if _, ok := common["initialMemoryPoolSizeDistributionsMB"].(map[string]any); ok {
			common["initialMemoryPoolSizeDistributionsMB"] = map[string]any{
				"Default": 8, "RealTime": 24, "WriteCombine": 4,
			}
		}
		for _, k := range []string{
			"BackgroundBlurSupported", "BackgroundReplacementSupported",
			"ReactionEffectsSupported", "StudioLightingSupported",
			"smartCameraSupported", "softISPSupported",
			"livePhotoVitalityScoringSupported", "objectDetectionSupported",
			"faceTrackingSupported", "visionDataDeliverySupported",
			"DCProcessingSupported", "StillImageGGMSupported",
			"SmartStyleRenderingSupported", "SmartStyleLearningSupported",
			"DepthDataDeliverySupported",
		} {
			if _, ok := common[k]; ok {
				common[k] = false
			}
		}
		delete(common, "DepthDataDeliveryConfigurations")
		for _, k := range []string{"SemanticRenderingVersion", "SWFRVersion", "DCProcessorVersion"} {
			if _, ok := common[k]; ok {
				common[k] = 0
			}
		}
	}
	return plist.Marshal(profile, plist.BinaryFormat)
}

func writeCameraFile(path string, data []byte) error {
	old, err := os.ReadFile(path)
	if err == nil && bytes.Equal(old, data) {
		return nil
	}
	if err != nil && !os.IsNotExist(err) {
		return err
	}
	return writeFileAtomic(path, data)
}

// The D27 software capture path can encode JPEG. Only seed the default when
// the guest user has not already selected a capture format.
func defaultCameraEncoding(root string) error {
	return seedCameraPreference(root, "com.apple.camera.plist", "CAMUserPreferenceCaptureEncodingBehavior", 1)
}

func seedCameraPreference(root, file, key string, value any) error {
	path := filepath.Join(root, "private/var/mobile/Library/Preferences", file)
	prefs := map[string]any{}
	raw, err := os.ReadFile(path)
	if err == nil {
		if _, err = plist.Unmarshal(raw, &prefs); err != nil {
			return err
		}
	} else if !os.IsNotExist(err) {
		return err
	}
	if _, ok := prefs[key]; ok {
		return nil
	}
	prefs[key] = value
	if key == "CAMUserPreferenceCaptureEncodingBehavior" {
		// CameraUI otherwise migrates Most Compatible back to High Efficiency
		// on first launch, requesting a file type the software encoder lacks.
		prefs["CAMUserPreferenceDidPerformSpatialOverCaptureHighEfficiencyUpgrade"] = true
	}
	out, err := plist.Marshal(prefs, plist.BinaryFormat)
	if err != nil {
		return err
	}
	if err = os.MkdirAll(filepath.Dir(path), 0755); err != nil {
		return err
	}
	return writeFileAtomic(path, out)
}

func publishCameraServices(path string) error {
	tree, err := readRegistry(path)
	if err != nil {
		return err
	}
	_, children, _ := registryNodes(tree)
	for _, child := range children {
		platform, services, _ := registryNodes(child)
		class, _ := platform.get("class")
		if class != vStr("AppleARMPE") {
			continue
		}
		ids := &ids{maxRegistryID(tree) + 1}
		for _, s := range cameraServices(ids) {
			idx := -1
			for i, entry := range services {
				node, _, _ := registryNodes(entry)
				cls, _ := node.get("class")
				if cls == vStr(s.class) {
					id, _ := node.get("id")
					v, ok := id.(vNum)
					if !ok {
						return fmt.Errorf("invalid %s service ID", s.class)
					}
					s.id = uint64(v)
					idx = i
					break
				}
			}
			if idx < 0 {
				services = append(services, nodeValue(s))
			} else {
				services[idx] = nodeValue(s)
			}
		}
		platform.set("children", services)
		return writeCameraFile(path, serializeRegistry(tree))
	}
	return fmt.Errorf("camera registry has no AppleARMPE")
}

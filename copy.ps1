param (
    [Parameter(Mandatory=$false)]
    [Switch]$useDebug,
    [Parameter(Mandatory=$false)]
    [Switch]$log
)

& ./build.ps1
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
if ($useDebug.IsPresent) {
    & adb push build/debug/libmodeldownloader.so /sdcard/ModData/com.beatgames.beatsaber/Modloader/mods/libmodeldownloader.so
} else {
    & adb push build/libmodeldownloader.so /sdcard/ModData/com.beatgames.beatsaber/Modloader/mods/libmodeldownloader.so
}

if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

& adb shell am force-stop com.beatgames.beatsaber
& adb shell am start com.beatgames.beatsaber/com.unity3d.player.UnityPlayerGameActivity
if ($log.IsPresent) {
    & ./log.ps1
}

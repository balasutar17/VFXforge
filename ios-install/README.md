# Putting VFX Forge on your own iPad (free, with your Apple ID)

1. Download `VFX-Forge-iPad-unsigned.zip` from the latest release and unzip
   it here, so `VFX Forge.app` sits beside `VFX Forge iPad.xcodeproj`.
2. Open `VFX Forge iPad.xcodeproj` in Xcode. In the target's Signing &
   Capabilities, choose your Personal Team (Xcode › Settings › Accounts to add
   your Apple ID).
3. Plug in the iPad, pick it at the top of the Xcode window, press Run.
4. The first time: on the iPad allow Developer Mode (Settings › Privacy &
   Security) and trust your Apple ID (Settings › General › VPN & Device
   Management).

The project builds a stand-in app, copies the real `VFX Forge.app` over it,
and Xcode signs the result with your Apple ID. With a free Apple ID the app
runs for 7 days; then press Run again.

# Steam Deck setup

The Steam Deck uses the [Linux release](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest). It's a native Linux build, so no Proton is needed.

1. In **Desktop Mode**, download the Linux release and extract the **OutRun Online Arcade** folder.
2. Run `OutRun Online Arcade.sh` once and select your OutRun Online Arcade XBLA package when asked. It's found automatically next to the game folder, in Downloads, on the Desktop or in your home folder. This imports the game and only happens once.
3. Add `OutRun Online Arcade.sh` to Steam as a non-Steam game (**Steam → Games → Add a Non-Steam Game to My Library**). Don't set a Proton version.
4. Return to **Game Mode** and start the game from your library.

The Steam Deck's controls work like a controller, with Steam Deck button icons in the game.

**Steam Deck OLED:** the game runs at 60 FPS. For the smoothest motion, set the refresh rate to 60 Hz in the performance overlay (**... button → Performance → Refresh Rate**).

**Extra courses and songs:** in the game, choose **Help & Options → Extra Courses**. Put your copy in the home folder or Downloads in Desktop Mode first. See [Extra courses](EXTRA-COURSES.md).

To import the game again, run `OutRun Online Arcade.sh --setup` in Desktop Mode.

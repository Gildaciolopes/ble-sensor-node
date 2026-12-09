# Records docs/media/fault-demo.gif: `make demo-gif` (needs vhs and a built tree).
# The run is deterministic (fixed seed); --speed only paces the replay for the recording.
Output docs/media/fault-demo.gif

Set Shell "bash"
Set FontSize 14
Set Width 1000
Set Height 620
Set Padding 16
Set Theme "Builtin Dark"
Set TypingSpeed 35ms

Hide
Type "export PS1='$ ' PATH=$PWD/build/tools/demo:$PATH && clear"
Enter
Show

Sleep 500ms
Type "bsn-faultdemo --drop 30 --speed 1"
Sleep 600ms
Enter
Wait+Screen@20s /simulated time/
Sleep 6s

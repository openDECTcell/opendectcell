# AVM FRITZ!Fon C6.
format = 1
id = avm-fritzfon-c6
kind = device
extends = avm
name = "AVM FRITZ!Fon C6"
source = "FRITZ!Box 7490 (OpenWrt 25.12.6, STUB 07.63), 2026-12-17; [CR 7490/A-0022], [CR 7490/A-0023]"
# source: observed 2026-12-17 on a 7490: the C6 brings up a link of its own every minute or so and holds it for 19 to 43 s,
# source: repeating a vendor {CC-FACILITY} on TV 6 (EMC 0x0B74) every 3 s; we disregard it (EN 300 175-5 section 10.4.2.3).
# source: With the link up it answered none of 7 pages: an incoming call did not ring.
# source: The vendor's 7490 host sends the SETUP over a link that is up, no page and no release ([CR 7490/A-0022] section 4.2),
# source: with the same audio mails as after a page ([CR 7490/A-0023] section 2).
# source: With lce.ring_on_link = setup the C6 rang on 4 of 4 calls that found its link up (3 with -a ringlink, 1 with this profile),
# source: G.722, audio both ways.
# source: Only tested on the 7490.
lce.ring_on_link = setup

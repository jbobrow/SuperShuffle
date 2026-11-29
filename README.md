# SuperShuffle
Enjoyed a quick game during Eric Zimmerman's book launch of The Rules We Break at NYU Game Center tonight and among other things, it made me feel inspired to recreate the game on Blinks.

## How to play
- Goal: get the largest cluster of the same color together by swapping colors with adjacent neighbors.
- Click a Blink to select it, then click an adjacent Blink to swap their colors.

## Auto-shuffle
Long-press any Blink and the whole board starts shuffling itself into clusters. Long-press again to stop it and keep playing by hand. Clicks are ignored while it runs.

Each Blink offers swaps to its neighbors, and a neighbor accepts only if the swap leaves the two of them with more same-color neighbors (the "Level 1 A.I." from the code's TODO list). For the first 45 seconds the board "runs hot": neutral swaps always go ahead and slightly bad ones sometimes do (simulated annealing), which shakes it out of dead ends where no single swap helps. After that only improving swaps happen, and the board settles, usually within about a minute. No color is ever lost or duplicated along the way.

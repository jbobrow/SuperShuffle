/*
    SuperShuffle™
    by Eric Zimmerman

    Goal: get the largest cluster of the same color together by swapping color with an adjacent neighbor
    Action:
    1. click Blink to enter select mode
    2. click adjacent Blink to swap

    AUTO-SHUFFLE (the "A.I." from the TODO list below):
    Long-press any Blink and the whole board starts shuffling itself into clusters.
    Long-press again to stop it and play by hand. While it runs, clicks are ignored.

    How it works:
    - Level 1: each Blink looks at its neighbors' colors and offers a swap to a neighbor.
      The neighbor accepts only if the swap leaves the two of them with more
      same-color neighbors overall.
    - Annealing: on its own, Level 1 gets stuck in "dead ends" where no single swap
      helps. So for the first 45 seconds the board runs hot: swaps that change nothing
      are always allowed, and swaps that hurt a little are sometimes allowed (less and
      less often as it cools). That shakes it out of dead ends. After that only
      improving swaps are allowed, and it settles.
    - Nothing is ever lost or duplicated: a swap is an offer and an answer, both with a
      number, and the answer to an offer never changes, so a lost or repeated message can
      only delay a swap.

    TODO:
      Custom color palette (bright and distinguishable colors)

    TODO:
      A.I.
      Level 1: An individual can determine which swap will result locally in more connected of the same color
               (done: see AUTO-SHUFFLE above)
      Level 2: An individual can report to neighbors it's preference for color...

    code by
    Jonathan Bobrow
    12.1.2022
    auto-shuffle added 2026-11-29
    --------------------
    Blinks by Move38
    Brought to life via Kickstarter 2018

    @madewithblinks
    www.move38.com
    --------------------
*/

Color colors[] = {CYAN, ORANGE, MAGENTA, YELLOW, GREEN};
byte numColors = 5;
byte myColorIndex;

enum States {
  IDLE,
  SELECTED,
  SWAP
};

byte myState = IDLE;

uint32_t selectedTime;

byte swapFace = 6;
byte swapColorIndex = numColors;
Timer swapTimer;

bool bFirstPressed = false;

#define SWAP_DURATION 600
#define FADE_DURATION 300

// ---- auto-shuffle ----
// Face value = aiCount * 15 + color * 3 + state   (0-59; 5 colors x 3 states x 4 counts)
// aiCount counts long-presses round 0-3: odd = auto-shuffle on. A Blink only ever follows
// a neighbor that is exactly one ahead, so the on/off news can't bounce back and forth.
byte aiCount = 0;
#define aiOn() (aiCount & 1)

#define DG_OFFER   1        // [type, nLo, nHi, my color, your color, my gain]
#define DG_ACCEPT  2        // [type, nLo, nHi, the color I give you]
#define DG_REJECT  3        // [type, nLo, nHi, 0]
#define NO_COLOR   255

// e^(-k/8) * 255 for k = 0..40 (the chance of accepting a swap that hurts, while hot)
const byte expTable[41] = {255, 225, 199, 175, 155, 136, 120, 106, 94, 83, 73, 64, 57, 50, 44, 39, 35, 30, 27, 24, 21, 18, 16, 14, 13, 11, 10, 9, 8, 7, 6, 5, 5, 4, 4, 3, 3, 2, 2, 2, 2};

#define ANNEAL_MS   45000   // hot phase: allow neutral and (sometimes) bad swaps
#define AI_SWAP_MS  200     // swap animation while auto-shuffling
#define SEND_GAP    60      // a newer datagram replaces an unsent one, so space them out
#define OFFER_RETRY 150

Timer annealTimer;          // running = hot
Timer offerTimer;           // when to make (or retry) an offer
Timer aiSwapTimer;          // the swap animation
byte aiFromColor;           // ...from this color
byte aiSwapFace;            // ...turning over from this face
uint16_t lastSend[6];
bool pending = false;       // waiting for an answer to my offer
byte pendFace;
byte pendColor;             // the color I expect the neighbor to have
int8_t pendGain;
uint16_t pendN;
uint16_t nextN = 0;
uint16_t decN[6];           // last offer number answered on this face (0 = none)
byte decColor[6];           // ...and the answer: the color given, or NO_COLOR = rejected
byte refused = 0;           // faces that turned down my current offer
byte seenColor[6];          // neighbors' colors last time I looked
uint16_t backoff = 100;

void setup() {
  // put your setup code here, to run once:
  randomize();
  myColorIndex = random(numColors - 1);
  setColor(colors[myColorIndex]);
}

void loop() {
  // put your main code here, to run repeatedly:

  // 0. auto-shuffle on/off: long-press here, or follow a neighbor that is one switch ahead
  if (buttonLongPressed()) {
    setAI((aiCount + 1) & 3);
  }
  FOREACH_FACE(f) {
    if (!isValueReceivedOnFaceExpired(f) && getLastValueReceivedOnFace(f) / 15 == ((aiCount + 1) & 3)) {
      setAI((aiCount + 1) & 3);
    }
  }
  handleDatagrams();   // (always: a swap already offered must be finished, even after "off")

  if (aiOn()) {
    buttonPressed();   // (clear it: clicks are ignored while auto-shuffling)
    aiLoop();
    // display: the color, turning over from the swap face during a swap
    if (!aiSwapTimer.isExpired()) {
      displaySwapColorsOnFace(colors[aiFromColor], colors[myColorIndex], aiSwapFace, AI_SWAP_MS - aiSwapTimer.getRemaining(), AI_SWAP_MS);
    } else {
      setColor(colors[myColorIndex]);
    }
    setValueSentOnAllFaces(encode(IDLE));
    return;
  }

  // 1. handle user interaction
  if (buttonPressed()) {

    // Toggle from IDLE to SELECTED or reverse
    if ( myState == IDLE ) {
      myState = SELECTED;
      selectedTime = millis();
    }
    else if ( myState == SELECTED ) {
      myState = IDLE;
    }

    if (!hasNeighborOfType(SELECTED)) {
      bFirstPressed = true;
    }

  }

  // 2. handle Blinks interaction
  // look at neighbors
  // if I am IDLE... nothing to do here
  // if I am SELECTED and a neighbor is SELECTED or SWAP, I go to SWAP
  // if I am SWAP and all neighbors are SWAP or IDLE, I go to IDLE
  FOREACH_FACE(f) {
    if (!isValueReceivedOnFaceExpired(f)) {
      byte neighborData = getLastValueReceivedOnFace(f);
      byte neighborState = getNeighborState(neighborData);
      byte neighborColorIndex = getNeighborColorIndex(neighborData);

      if ( myState == IDLE ) {
        // nothing to do here
      }
      else if ( myState == SELECTED ) {
        if ( neighborState == SELECTED || neighborState == SWAP ) {
          myState = SWAP;
          swapFace = f;
          swapColorIndex = neighborColorIndex;
          swapTimer.set(SWAP_DURATION);
        }
      }
      else if ( myState == SWAP ) {
        // nothing to do here
      }
    }
  }

  if ( myState == SWAP && !hasNeighborOfType(SELECTED) && swapTimer.isExpired() ) {

    bFirstPressed = false; // reset the first pressed variable
    myState = IDLE;
    myColorIndex = swapColorIndex;
  }


  // 3. display the Blinks state
  if ( myState == IDLE ) {
    setColor( colors[myColorIndex] );
  }
  else if ( myState == SELECTED ) {
    displaySelected(colors[myColorIndex]);
  }
  else if ( myState == SWAP ) {
    displaySwapColorsOnFace(colors[myColorIndex], colors[swapColorIndex], swapFace, SWAP_DURATION - swapTimer.getRemaining(), SWAP_DURATION);
  }

  // 4. communicate my color and state
  setValueSentOnAllFaces(encode(myState));
}

/*
   Shows that a piece has been selected and waiting for a swap partner
*/
void displaySelected(Color c) {
  byte bri =  64 + (3 * sin8_C( 128 + (millis() - selectedTime) / 6) / 4);
  setColor( dim(colors[myColorIndex], bri));
}

/*
   a: starting color
   b: ending color
   offset: face that the swap is happening on
   t: time since animation started
   duration: length of the whole animation
*/
void displaySwapColorsOnFace(Color a, Color b, byte offset, uint16_t t, uint16_t duration) {

  byte face_shifted;

  // Simple version - hard transition
  FOREACH_FACE(f) {
    if (!bFirstPressed) {
      face_shifted = (f + offset) % 6;
    }
    else {
      face_shifted = ((5 - f + offset) % 6);
    }

    if (t > (f * duration) / 6) {
      setColorOnFace(b, face_shifted);
    }
    else {
      setColorOnFace(a, face_shifted);
    }
  }
}

/*
 * Function that returns if the Blink has any neighbors of a specific type
 */
bool hasNeighborOfType(byte type) {

    FOREACH_FACE(f) {
      if (!isValueReceivedOnFaceExpired(f)) {
        byte neighborData = getLastValueReceivedOnFace(f);
        byte neighborState = getNeighborState(neighborData);
        if ( neighborState == type ) {
          return true;
        }
      }
    }

    return false;
}

byte encode(byte state) {
  return aiCount * 15 + myColorIndex * 3 + state;
}

byte getNeighborState(byte data) {
  return (data % 15) % 3;
}

byte getNeighborColorIndex(byte data) {
  return (data % 15) / 3;
}

// ============ auto-shuffle ============

void setAI(byte count) {
  aiCount = count;
  myState = IDLE;            // drop any half-made selection or swap
  bFirstPressed = false;
  if (aiOn()) {
    annealTimer.set(ANNEAL_MS);
    refused = 0;
    backoff = 100;
    offerTimer.set(random(200));   // don't all fire at once
  }
}

// how many of my neighbors (other than face excl) show color c
byte same(byte c, byte excl) {
  byte n = 0;
  FOREACH_FACE(g) {
    if (g != excl && !isValueReceivedOnFaceExpired(g) && getNeighborColorIndex(getLastValueReceivedOnFace(g)) == c) {
      n++;
    }
  }
  return n;
}

void sendMsg(byte f, byte type, uint16_t n, byte a1, byte a2, byte a3) {
  byte d[6] = {type, (byte)n, (byte)(n >> 8), a1, a2, a3};
  sendDatagramOnFace(d, type == DG_OFFER ? 6 : 4, f);
  lastSend[f] = millis();
}

// Only queue a datagram on a face if we haven't queued one there very recently: a newer
// datagram replaces an unsent one, and an answer must not be replaced by a retry.
bool canSend(byte f) {
  return !isValueReceivedOnFaceExpired(f) && (uint16_t)((uint16_t)millis() - lastSend[f]) > SEND_GAP;
}

void colorChanged(byte from, byte face) {
  aiFromColor = from;
  aiSwapFace = face;
  aiSwapTimer.set(AI_SWAP_MS);
  refused = 0;
  backoff = 100;
}

void sendOffer() {
  sendMsg(pendFace, DG_OFFER, pendN, myColorIndex, pendColor, (byte)pendGain);
  offerTimer.set(OFFER_RETRY);
}

void finishOffer(bool accepted) {
  pending = false;
  if (!accepted && backoff < 800) {
    backoff *= 2;            // nothing worth doing: look again less often
  }
  offerTimer.set(accepted ? AI_SWAP_MS + random(100) : backoff / 2 + random(backoff / 2));
}

void aiLoop() {
  // a neighbor whose color changed is worth asking again
  FOREACH_FACE(f) {
    byte c = getNeighborColorIndex(getLastValueReceivedOnFace(f));
    if (c != seenColor[f]) {
      seenColor[f] = c;
      refused &= ~(1 << f);
      backoff = 100;
    }
  }
  if (pending || !offerTimer.isExpired() || !aiSwapTimer.isExpired()) {
    return;   // (retries happen in handleDatagrams)
  }
  bool hot = !annealTimer.isExpired();
  // Pick a neighbor to offer my color to. Hot: any neighbor with a different color.
  // Cold: the one whose color I'd most like to have.
  byte start = random(5);
  int8_t best = hot ? -6 : -1;
  for (byte k = 0; k < 6; k++) {
    byte p = (start + k) % 6;
    if (!canSend(p) || (refused & (1 << p))) {
      continue;
    }
    byte c = getNeighborColorIndex(getLastValueReceivedOnFace(p));
    if (c == myColorIndex) {
      continue;
    }
    int8_t gain = same(c, p) - same(myColorIndex, p);
    if (hot || gain > best) {
      best = gain;
      pendFace = p;
      pendColor = c;
      if (hot) {
        break;
      }
    }
  }
  if (best == (hot ? -6 : -1)) {
    finishOffer(false);
    return;
  }
  pending = true;
  pendGain = best;
  if (++nextN == 0) {
    nextN = 1;
  }
  pendN = nextN;
  sendOffer();
}

// Would I take color a in exchange for my color b, given the offerer gains gainA?
bool worthIt(int8_t gainA, byte a, byte f) {
  int8_t gain = gainA + same(a, f) - same(myColorIndex, f);
  if (gain > 0) {
    return true;
  }
  if (annealTimer.isExpired()) {
    return false;            // cold: only swaps that help
  }
  // Hot: accept with probability e^(gain/T), T falling from 1.5 to 0 over the hot phase
  // (a swap that changes nothing always goes ahead). T is in 1/64ths, x = -gain/T in 1/8ths.
  byte T64 = annealTimer.getRemaining() / (ANNEAL_MS / 96) + 1;
  uint16_t x8 = (uint16_t)(-gain) * 512 / T64;
  return x8 <= 40 && random(254) < expTable[x8];
}

void answerOffer(byte f, uint16_t n, byte a, byte b, int8_t gainA) {
  if (n != decN[f]) {        // a new offer: decide once, and stick to it
    decN[f] = n;
    decColor[f] = NO_COLOR;
    if (aiOn() && !pending && myColorIndex == b && a != b && worthIt(gainA, a, f)) {
      decColor[f] = myColorIndex;   // what I give away
      myColorIndex = a;
      colorChanged(b, f);
    }
  }
  if (decColor[f] == NO_COLOR) {
    sendMsg(f, DG_REJECT, n, 0, 0, 0);
  } else {
    sendMsg(f, DG_ACCEPT, n, decColor[f], 0, 0);
  }
}

void handleDatagrams() {
  FOREACH_FACE(f) {
    if (isDatagramReadyOnFace(f)) {
      const byte *d = getDatagramOnFace(f);
      uint16_t n = d[1] | (d[2] << 8);
      if (d[0] == DG_OFFER && getDatagramLengthOnFace(f) == 6) {
        answerOffer(f, n, d[3], d[4], (int8_t)d[5]);
      } else if (pending && f == pendFace && n == pendN) {
        if (d[0] == DG_ACCEPT) {
          byte was = myColorIndex;
          myColorIndex = d[3];
          colorChanged(was, f);
          finishOffer(true);
        } else if (d[0] == DG_REJECT) {
          refused |= 1 << f;  // don't ask this neighbor again until something changes
          finishOffer(false);
        }
      }
      markDatagramReadOnFace(f);
    }
  }
  // Keep asking until the neighbor answers: answers are sticky, so retries are safe.
  // (If the neighbor is taken away for good, this Blink just stops offering: giving up
  // could duplicate a color if the neighbor had already said yes.)
  if (pending && offerTimer.isExpired() && canSend(pendFace)) {
    sendOffer();
  }
}

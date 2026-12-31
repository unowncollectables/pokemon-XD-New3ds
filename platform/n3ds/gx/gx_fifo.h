// The graphics chip's command side: rings of commands, how far they have been
// read, the marks in them, and the interrupts the game waits for.
//
// XD records every layer of a picture into a ring of its own. At the end of a
// frame it hands them over piece by piece: it sets the ring, a break point at the
// piece's end, and waits for the interrupt that says the chip got there. Then it
// gives the next piece, and last of all a short one that copies the finished
// picture to the television's memory. All of that is kept as it is.
//
// What is different: the pieces are read by the processor, in one go, at the
// next safe point, as an "interrupt" of the system layer (xd_system.h). While
// they are read, everything the 3DS's own graphics chip will need is copied or
// converted. So a mark (GXSetDrawSync) counts as reached when it has been read:
// from then on the game may change its data. Two things wait until the 3DS's
// chip has really finished the picture, because the game shows or reuses what it
// made: the break point behind a copy to the television's memory, and GXSetDrawDone.
#pragma once
#include <cstdint>

#include "xd_pipe.h"

// The side that reads the commands. Set before the first command is played.
struct XdGpReader {
  virtual void play(const uint8_t* commands, uint32_t bytes) = 0;
  // A picture was handed to the 3DS's chip and is not finished yet.
  virtual bool drawing() = 0;
  // The rest of the piece that was being read will never come.
  virtual void abort() = 0;

 protected:
  ~XdGpReader() = default;
};
void xd_gp_set_reader(XdGpReader* reader);

// For the reader, while it plays.
void xd_gp_token(uint16_t value, bool interrupt);  // a mark
void xd_gp_finish();                               // the "all drawn" command
// Any thread: the 3DS's chip has finished a picture.
void xd_gp_drawn();

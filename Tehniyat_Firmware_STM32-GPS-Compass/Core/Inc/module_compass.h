/* The GPS module's own compass, on PA9 and PA10. The two wires may be either way
   round: the program tries both. Results are read by the dashboard through ST-LINK. */
#ifndef MODULE_COMPASS_H
#define MODULE_COMPASS_H
#include <stdint.h>

typedef struct {
  uint32_t magic;     /* 0x4D4F4433                                                 */
  uint32_t count;     /* goes up by 1 with every reading                            */
  uint32_t chip;      /* 0 none, 1 HMC5883L, 2 QMC5883L, 3 IST8310, 4 QMC5883P, 9 unknown */
  uint32_t address;   /* I2C address of the chip in use                             */
  uint32_t order;     /* 1: SCL on PA9, SDA on PA10.  2: the other way round        */
  uint32_t lines;     /* bit 0: PA9 is held high from outside, bit 1: PA10          */
  uint32_t scans;     /* how many times we have searched                            */
  uint32_t seen;      /* up to 4 addresses that answered, one per byte              */
  float    mag[3];    /* field in mG, in the chip's own axes, right-handed          */
  uint32_t rejected;  /* readings thrown away because the wires lost a bit          */
} ModuleCompass_t;

extern volatile ModuleCompass_t module_compass;
void ModuleCompass_Poll(void);    /* call often; never waits long */
#endif

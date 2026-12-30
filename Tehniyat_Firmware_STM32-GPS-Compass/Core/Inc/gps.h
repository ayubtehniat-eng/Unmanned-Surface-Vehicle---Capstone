/* GPS module (u-blox) on USART2: module TX -> PA3, module RX -> PA2, 38400 baud */
#ifndef GPS_H
#define GPS_H
#include <stdint.h>

#define GPS_LINE_MAX 100          /* NMEA lines are at most 82 characters */

void Gps_Init(void);
/* Copies the next complete line, with its line ending. Returns its length, or 0 if none yet. */
int  Gps_ReadLine(char line[GPS_LINE_MAX]);
/* Writes "$body*checksum\r\n". Returns the length. */
int  Nmea_Wrap(char *out, int size, const char *body);
#endif

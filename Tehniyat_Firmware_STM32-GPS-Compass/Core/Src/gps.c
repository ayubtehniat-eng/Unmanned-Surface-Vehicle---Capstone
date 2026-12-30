/* GPS receiver on USART2 (PA3 in, PA2 out).
   The interrupt puts every byte in a ring, so nothing is lost while the main
   loop reads the compass. The main loop takes whole lines out. */
#include "main.h"
#include "gps.h"
#include <stdio.h>

#define GPS_BAUD 38400u
#define RING     2048u            /* over 2 s of messages; must be a power of 2 */

static volatile uint8_t  ring[RING];
static volatile uint32_t head;    /* written only by the interrupt */
static uint32_t tail;             /* written only by the main loop */

static void store(uint8_t c)
{
  if (head - tail < RING) { ring[head % RING] = c; head++; }
}

void USART2_IRQHandler(void)
{
  uint32_t isr = USART2->ISR;
  if (isr & USART_ISR_RXNE) store((uint8_t)USART2->RDR);
  USART2->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF | USART_ICR_PECF;
}

void Gps_Init(void)
{
  GPIO_InitTypeDef pins = {0};
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_USART2_CLK_ENABLE();
  pins.Pin = GPIO_PIN_2 | GPIO_PIN_3;
  pins.Mode = GPIO_MODE_AF_PP;
  pins.Pull = GPIO_PULLUP;        /* stays quiet if the module is unplugged */
  pins.Speed = GPIO_SPEED_FREQ_HIGH;
  pins.Alternate = GPIO_AF7_USART2;
  HAL_GPIO_Init(GPIOA, &pins);

  USART2->CR1 = 0;
  USART2->BRR = (HAL_RCC_GetPCLK1Freq() + GPS_BAUD / 2) / GPS_BAUD;
  USART2->CR1 = USART_CR1_UE | USART_CR1_RE | USART_CR1_TE | USART_CR1_RXNEIE;
  HAL_NVIC_SetPriority(USART2_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(USART2_IRQn);
}

int Gps_ReadLine(char line[GPS_LINE_MAX])
{
  static char part[GPS_LINE_MAX];
  static int  n;
  while (tail != head)
  {
    char c = (char)ring[tail % RING];
    tail++;
    if (c == '$') n = 0;                       /* always start afresh at a $ */
    if (n < GPS_LINE_MAX) part[n++] = c;
    if (c == '\n')
    {
      int len = n;
      n = 0;
      if (part[0] == '$' && part[len - 1] == '\n')     /* drop broken lines */
      {
        for (int i = 0; i < len; i++) line[i] = part[i];
        return len;
      }
    }
  }
  return 0;
}

int Nmea_Wrap(char *out, int size, const char *body)
{
  uint8_t x = 0;
  for (const char *p = body; *p; p++) x ^= (uint8_t)*p;
  return snprintf(out, size, "$%s*%02X\r\n", body, x);
}

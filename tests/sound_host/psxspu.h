/* The sound chip's registers and memory, as tests/sound_test.cpp plays
 * them on this machine. */
#ifndef SOUND_HOST_PSXSPU_H
#define SOUND_HOST_PSXSPU_H

#include <stddef.h>
#include <stdint.h>

extern unsigned short g_awHostSpuVoice[24][8];
extern unsigned short g_awHostSpuKeys[4];
extern unsigned short g_awHostSpuMaster[2];

#define SPU_CH_VOL_L(N) g_awHostSpuVoice[N][0]
#define SPU_CH_VOL_R(N) g_awHostSpuVoice[N][1]
#define SPU_CH_FREQ(N) g_awHostSpuVoice[N][2]
#define SPU_CH_ADDR(N) g_awHostSpuVoice[N][3]
#define SPU_CH_ADSR1(N) g_awHostSpuVoice[N][4]
#define SPU_CH_ADSR2(N) g_awHostSpuVoice[N][5]
#define SPU_CH_ADSR_VOL(N) g_awHostSpuVoice[N][6]
#define SPU_KEY_ON1 g_awHostSpuKeys[0]
#define SPU_KEY_ON2 g_awHostSpuKeys[1]
#define SPU_KEY_OFF1 g_awHostSpuKeys[2]
#define SPU_KEY_OFF2 g_awHostSpuKeys[3]
#define SPU_STAT 0
#define DMA_CHCR(N) 0U
#define SPU_MASTER_VOL_L g_awHostSpuMaster[0]
#define SPU_MASTER_VOL_R g_awHostSpuMaster[1]

typedef enum { SPU_TRANSFER_BY_DMA = 0, SPU_TRANSFER_BY_IO = 1 } SPU_TransferMode;
typedef enum { SPU_TRANSFER_PEEK = 0, SPU_TRANSFER_WAIT = 1 } SPU_WaitMode;

void SpuInit(void);
size_t SpuRead(uint32_t *data, size_t size);
size_t SpuWrite(const uint32_t *data, size_t size);
SPU_TransferMode SpuSetTransferMode(SPU_TransferMode mode);
uint32_t SpuSetTransferStartAddr(uint32_t addr);
int SpuIsTransferCompleted(int mode);

#endif

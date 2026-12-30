/* Wing Commander II's flight for two players. */
#include "wc1.h"
#include "ps1/ps1.h"

void Ps1InitializeSplit(void)
{
}

int Ps1SplitActive(void)
{
    return 0;
}

/* RunSpaceFlight has drawn a frame and is about to show it. */
void SdlDeferFlightFrame(int flightLoop)
{
    (void)flightLoop;
}

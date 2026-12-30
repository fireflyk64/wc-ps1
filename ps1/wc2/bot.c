/* A test pilot for Wing Commander II, in a build with PS1_BOT: it flies
 * with the pad's buttons, as a player would (see ps1/bot.c). */
#include "wc1.h"
#include "ps1/ps1.h"

#ifdef PS1_BOT

unsigned int Ps1BotButtons(int player, int afterburner)
{
    (void)player;
    (void)afterburner;
    return 0;
}

void Ps1BotFlightStarted(void)
{
}

void Ps1BotFlightEnded(void)
{
}

#endif

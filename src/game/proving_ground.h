#pragma once

// A bench of ship designs (docs/LocalLLM/tactical.md 5a), run by the turn oracle after the last turn of a
// recorded game (/oracle-duels): every empire builds a fleet of each kind of tactical design for the same
// money and fights the ordinary designs of a rival, both as attacker and as defender, with no retreat. In
// the games themselves the weaker side leaves at once, so their battles measure fleets, not designs. The
// game is spent afterwards: nothing is put back.
namespace proving_ground {

    // Plays the duels and writes a "duel:" line for each. `devices`: also every special device by itself (slow).
    void Run(bool devices);

} // namespace proving_ground

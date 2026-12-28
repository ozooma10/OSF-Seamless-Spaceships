#pragma once

// A ramp or door that moves blocks or frees the way for everybody who walks there. The game notes each move, and works out the
// new paths once nothing around there has moved for 5 s (fUpdateDelayTimeSC). A move before that copies the notes on the same
// door twice, so they double every time. After about 20 such moves the copying takes seconds, and the picture stands still
// meanwhile. A ramp hardly moves that often in the plain game, but it does when somebody saves in an airlock again and again.
namespace OSF::Seamless::NavObstacles
{
    [[nodiscard]] bool AreHooksInstalled();
}

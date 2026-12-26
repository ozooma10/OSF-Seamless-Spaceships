#include "LadderApproach.h"
#include "TestHarness.h"

#include <initializer_list>

using namespace OSF::Seamless;

void TestLadderApproach()
{
    // From 2.3 m away they walk until they are close.
    {
        LadderApproach approach;
        float          metersAway = 2.3f;
        double         ms = 1000.0;
        for (; approach.ShouldWalk(metersAway, 0.1f, ms); ms += 20.0) {
            metersAway -= 0.06f;
        }
        CHECK(metersAway <= 1.2f && metersAway > 1.1f);
        CHECK(!approach.ShouldWalk(2.0f, 0.0f, ms));  // and not again
    }
    // Not from close by, and not when the ladder is somewhere else than ahead.
    CHECK(!LadderApproach{}.ShouldWalk(1.0f, 0.0f, 1000.0));
    CHECK(!LadderApproach{}.ShouldWalk(2.0f, -1.0f, 1000.0));
    // Whoever cannot get there does not wait for it long, nor does somebody very slow.
    for (const float metersPerFrame : { 0.0f, 0.005f }) {
        LadderApproach approach;
        float          metersAway = 2.3f;
        double         ms = 1000.0;
        for (; approach.ShouldWalk(metersAway, 0.0f, ms); ms += 20.0) {
            metersAway -= metersPerFrame;
        }
        CHECK(ms - 1000.0 < 950.0 && metersAway > 1.2f);
    }
}

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define SHOT_HOST_TEST 1
#include "core_screenshot.inc.c"

int main(void)
{
    shot_tap_detector_t d;

    /* 1. Steady 1g gravity and slow wrist tilt must never trigger */
    shot_tap_reset(&d);
    for (uint32_t i = 0; i < 40; i++) {
        assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, i * 40u) == 0);
    }
    for (uint32_t i = 40; i < 80; i++) {
        float tilt = (float)(i - 40) * 0.2f;
        assert(shot_tap_feed(&d, tilt, 0.0f, 9.81f - tilt, i * 40u) == 0);
    }

    /* 2. Double tap alone must NOT trigger */
    shot_tap_reset(&d);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 0u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 24.0f, 100u) == 0); /* tap 1 */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 140u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 25.0f, 400u) == 0); /* tap 2 */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 440u) == 0);
    assert(d.tap_count == 2u);

    /* 3. Rapid triple tap within 1500 ms triggers exactly once */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 24.0f, 700u) == 1); /* tap 3 */

    /* 4. Immediate taps inside cooldown must be ignored */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 740u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 26.0f, 1000u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 1040u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 26.0f, 1300u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 1340u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 26.0f, 1600u) == 0);

    /* 5. Single knock ringing inside 160 ms debounce counts as 1 tap only */
    shot_tap_reset(&d);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 0u) == 0);
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 25.0f, 100u) == 0); /* tap 1 */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 140u) == 0); /* rebound inside debounce */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 25.0f, 180u) == 0); /* rebound inside debounce */
    assert(d.tap_count == 1u);

    /* 6. Window expiration (>1500 ms) resets count */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 9.81f, 1960u) == 0); /* return to rest */
    assert(shot_tap_feed(&d, 0.0f, 0.0f, 25.0f, 2000u) == 0); /* new tap 1 */
    assert(d.tap_count == 1u);

    printf("test_screenshot_tap: ALL PASSED\n");
    return 0;
}

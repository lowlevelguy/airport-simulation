#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "gui_anim.h"


/* Private variables ---------------------------------------------------------*/
// Too large for the stack
static gui_store_t store;
static gui_anim_t anim;

// Entrance of the imaginary view every test places its passengers in
#define EX	100
#define EY	300


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Takes a passenger out of every lane of the store.
 *
 * @param i: index in store.pax
 */
static void lane_remove(int32_t i) {
	for (int32_t l = 0; l < GUI_LANES; l++) {
		gui_lane_t* lane = &store.lanes[l];
		uint8_t k = 0;
		for (uint8_t j = 0; j < lane->count; j++) {
			if ((int32_t)lane->pax[j] != i) {
				lane->pax[k] = lane->pax[j];
				k++;
			}
		}
		lane->count = k;
	}
}

/**
 * @brief Puts a passenger at the tail of a lane, as a PASSENGER_MOVED would.
 *
 * @param i: index in store.pax
 * @param id: passenger_id
 * @param stage: gui_stage_e value
 * @param lane: lane within the stage
 */
static void pax_move(int32_t i, uint16_t id, uint8_t stage, uint8_t lane) {
	lane_remove(i);
	store.pax[i].used = true;
	store.pax[i].id = id;
	store.pax[i].slot = (uint8_t)(i % GUI_FLIGHTS);
	store.pax[i].location = GUI_LOCATION(stage, lane);

	gui_lane_t* l = &store.lanes[gui_store_lane_index(stage, lane)];
	l->pax[l->count] = (uint8_t)i;
	l->count++;
}

/**
 * @brief Removes a passenger from the store.
 *
 * @param i: index in store.pax
 */
static void pax_gone(int32_t i) {
	lane_remove(i);
	(void)memset(&store.pax[i], 0, sizeof(store.pax[i]));
}

/**
 * @brief Places a passenger with the shared entrance.
 *
 * @param i: index in store.pax
 * @param tx: target x
 * @param ty: target y
 * @param out: sprite
 */
static void place(int32_t i, int32_t tx, int32_t ty, gui_anim_sprite_t* out) {
	gui_anim_place(&anim, &store, i, tx, ty, EX, EY, out);
}

/**
 * @brief Runs a frame in which the view places nobody.
 *
 * @param dt: frame time
 */
static void frame_empty(uint32_t dt) {
	gui_anim_frame(&anim, &store, dt);
	gui_anim_finish(&anim, &store);
}

/**
 * @brief Runs a frame placing one passenger.
 *
 * @param dt: frame time
 * @param i: index in store.pax
 * @param tx: target x
 * @param ty: target y
 * @param out: sprite
 */
static void frame_one(uint32_t dt, int32_t i, int32_t tx, int32_t ty, gui_anim_sprite_t* out) {
	gui_anim_frame(&anim, &store, dt);
	place(i, tx, ty, out);
	gui_anim_finish(&anim, &store);
}

/**
 * @brief Number of live ghosts.
 *
 * @return the count
 */
static int32_t ghosts_alive(void) {
	int32_t n = 0;
	for (int32_t g = 0; g < GUI_MAX_GHOSTS; g++) {
		if (anim.ghosts[g].used == true) {
			n++;
		}
	}
	return n;
}

/**
 * @brief The live ghost of a passenger.
 *
 * @param id: passenger_id
 *
 * @return the ghost, or NULL
 */
static const gui_ghost_t* ghost_of(uint16_t id) {
	for (int32_t g = 0; g < GUI_MAX_GHOSTS; g++) {
		if ((anim.ghosts[g].used == true) && (anim.ghosts[g].pax_id == id)) {
			return &anim.ghosts[g];
		}
	}
	return NULL;
}


void setUp(void) {
	(void)memset(&store, 0, sizeof(store));
	gui_anim_init(&anim);
}

void tearDown(void) {
}


/* Tests ---------------------------------------------------------------------*/
static void test_hops_table(void) {
	const uint8_t ci0 = GUI_LOCATION(GUI_STAGE_CHECKIN, 0);
	const uint8_t ci1 = GUI_LOCATION(GUI_STAGE_CHECKIN, 1);
	const uint8_t pp0 = GUI_LOCATION(GUI_STAGE_PASSPORT, 0);
	const uint8_t se0 = GUI_LOCATION(GUI_STAGE_SECURITY, 0);
	const uint8_t se3 = GUI_LOCATION(GUI_STAGE_SECURITY, 3);
	const uint8_t lo2 = GUI_LOCATION(GUI_STAGE_LOUNGE, 2);
	const uint8_t bo2 = GUI_LOCATION(GUI_STAGE_BOARDING, 2);

	// Equal
	TEST_ASSERT_EQUAL_INT32(0, gui_anim_hops(ci0, ci0));
	TEST_ASSERT_EQUAL_INT32(0, gui_anim_hops(GUI_LOC_UNROUTED, GUI_LOC_UNROUTED));
	TEST_ASSERT_EQUAL_INT32(0, gui_anim_hops(GUI_LOC_OUTSIDE, GUI_LOC_OUTSIDE));
	TEST_ASSERT_EQUAL_INT32(0, gui_anim_hops(GUI_LOC_OUTSIDE, GUI_LOC_UNROUTED));

	// Lane change within a stage
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(ci0, ci1));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(se3, se0));

	// Removal
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(ci0, GUI_LOCATION_REMOVED));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(bo2, GUI_LOCATION_REMOVED));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(se0, GUI_LOC_OUTSIDE));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(GUI_LOC_UNROUTED, GUI_LOCATION_REMOVED));

	// Backwards (send-back)
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(se0, pp0));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(se0, ci1));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(bo2, ci0));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(ci0, GUI_LOC_UNROUTED));

	// Forward
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(ci0, pp0));
	TEST_ASSERT_EQUAL_INT32(2, gui_anim_hops(ci1, se0));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(pp0, se3));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(se0, lo2));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(lo2, bo2));
	TEST_ASSERT_EQUAL_INT32(4, gui_anim_hops(ci0, bo2));

	// From outside: the stage before check-in
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(GUI_LOC_UNROUTED, ci1));
	TEST_ASSERT_EQUAL_INT32(1, gui_anim_hops(GUI_LOC_OUTSIDE, ci0));
	TEST_ASSERT_EQUAL_INT32(3, gui_anim_hops(GUI_LOC_OUTSIDE, se0));
	TEST_ASSERT_EQUAL_INT32(5, gui_anim_hops(GUI_LOC_UNROUTED, bo2));
}

static void test_ease_out(void) {
	TEST_ASSERT_TRUE(gui_anim_ease_out(0.0f) < 0.0001f);
	TEST_ASSERT_TRUE(gui_anim_ease_out(1.0f) > 0.9999f);
	TEST_ASSERT_TRUE(gui_anim_ease_out(-1.0f) < 0.0001f);
	TEST_ASSERT_TRUE(gui_anim_ease_out(2.0f) > 0.9999f);
	TEST_ASSERT_TRUE(gui_anim_ease_out(2.0f) < 1.0001f);

	float prev = gui_anim_ease_out(0.0f);
	for (int32_t i = 1; i <= 100; i++) {
		float t = (float)i / 100.0f;
		float e = gui_anim_ease_out(t);
		TEST_ASSERT_TRUE(e > prev);
		if (i < 100) {
			TEST_ASSERT_TRUE(e > t);		// ahead of linear: fast start, slow end
		}
		prev = e;
	}
}

static void test_first_placement_snaps(void) {
	gui_anim_sprite_t s = {0};

	// Already at check-in on the previous frame: no walk
	pax_move(0, 1, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	frame_one(16, 0, 50, 100, &s);
	TEST_ASSERT_EQUAL_INT32(50, s.x);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
	TEST_ASSERT_FALSE(s.back);

	// First seen at security (a snapshot joining a run): three hops from outside, snaps
	pax_move(1, 2, GUI_STAGE_SECURITY, 0);
	frame_one(16, 1, 70, 120, &s);
	TEST_ASSERT_EQUAL_INT32(70, s.x);
	TEST_ASSERT_EQUAL_INT32(120, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_one_hop_walks_in_from_the_entrance(void) {
	gui_anim_sprite_t s = {0};

	// id 140: phase offset 140 * 37 = 74 gait periods, so the first step frame is 1
	pax_move(0, 140, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	pax_move(0, 140, GUI_STAGE_PASSPORT, 0);
	frame_one(0, 0, EX, 100, &s);
	TEST_ASSERT_EQUAL_INT32(EX, s.x);
	TEST_ASSERT_EQUAL_INT32(EY, s.y);
	TEST_ASSERT_TRUE(s.back);
	TEST_ASSERT_EQUAL_UINT8(1, s.gait);

	// 200 px at 4 ms per pixel, clamped to 250 ms; linear, so half-way at 125 ms
	for (uint32_t t = 10; t <= 250; t += 10) {
		frame_one(10, 0, EX, 100, &s);
		if (t < 250) {
			int32_t expect_y = EY - (int32_t)((200u * t) / 250u);
			TEST_ASSERT_INT32_WITHIN(1, expect_y, s.y);
			TEST_ASSERT_TRUE(s.back);
			TEST_ASSERT_EQUAL_UINT8((((t / 70u) % 2u) == 0u) ? 1 : 2, s.gait);
		}
		if (t == 120) {
			TEST_ASSERT_EQUAL_INT32(204, s.y);
		}
	}
	TEST_ASSERT_EQUAL_INT32(EX, s.x);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
	TEST_ASSERT_FALSE(s.back);

	// Settled: stays put
	frame_one(10, 0, EX, 100, &s);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_walk_down_faces_front_and_short_walk_is_clamped(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 140, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	pax_move(0, 140, GUI_STAGE_PASSPORT, 0);

	// Entrance 20 px above the target: 80 ms by distance, clamped to 140 ms; front-facing
	gui_anim_frame(&anim, &store, 0);
	gui_anim_place(&anim, &store, 0, EX, EY + 20, EX, EY, &s);
	gui_anim_finish(&anim, &store);
	TEST_ASSERT_FALSE(s.back);
	TEST_ASSERT_TRUE(s.gait > 0u);
	for (uint32_t t = 10; t <= 140; t += 10) {
		gui_anim_frame(&anim, &store, 10);
		gui_anim_place(&anim, &store, 0, EX, EY + 20, EX, EY, &s);
		gui_anim_finish(&anim, &store);
		if (t == 130) {
			TEST_ASSERT_TRUE(s.gait > 0u);
			TEST_ASSERT_FALSE(s.back);
		}
	}
	TEST_ASSERT_EQUAL_INT32(EY + 20, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_lane_change_walks_horizontally(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 140, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	frame_one(16, 0, 50, 100, &s);

	// One hop (a lane change): 32 px, so the minimum walk of 140 ms, front-facing
	pax_move(0, 140, GUI_STAGE_CHECKIN, 1);
	for (uint32_t t = 10; t <= 140; t += 10) {
		frame_one(10, 0, 82, 100, &s);
		if (t == 70) {
			TEST_ASSERT_EQUAL_INT32(66, s.x);			// linear: half-way
		}
		if (t < 140) {
			TEST_ASSERT_TRUE(s.gait > 0u);
			TEST_ASSERT_FALSE(s.back);
		}
	}
	TEST_ASSERT_EQUAL_INT32(82, s.x);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_queue_shift_by_one_eases(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_CHECKIN, 0);
	pax_move(1, 2, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	gui_anim_frame(&anim, &store, 16);
	place(0, 50, 100, &s);
	place(1, 50, 116, &s);
	gui_anim_finish(&anim, &store);
	TEST_ASSERT_EQUAL_INT32(116, s.y);

	// The head leaves: the second passenger moves up one slot in 140 ms, ease-out
	pax_gone(0);
	for (uint32_t t = 10; t <= 140; t += 10) {
		frame_one(10, 1, 50, 100, &s);
		if (t == 70) {
			TEST_ASSERT_EQUAL_INT32(104, s.y);			// 116 - 16 * ease_out(0.5)
		}
		if (t < 140) {
			TEST_ASSERT_TRUE(s.gait > 0u);
			TEST_ASSERT_TRUE(s.back);
		}
	}
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
	TEST_ASSERT_FALSE(s.back);
}

static void test_pitch_change_eases_like_a_slot_shift(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_CHECKIN, 0);
	pax_move(1, 2, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	frame_one(16, 1, 50, 116, &s);

	// Same position, the queue tightened from 16 to 14 px
	frame_one(70, 1, 50, 114, &s);
	TEST_ASSERT_EQUAL_INT32(115, s.y);				// 116 - 2 * 0.75 = 114.5, rounded away
	frame_one(70, 1, 50, 114, &s);
	TEST_ASSERT_EQUAL_INT32(114, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_queue_shift_by_two_snaps(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_CHECKIN, 0);
	pax_move(1, 2, GUI_STAGE_CHECKIN, 0);
	pax_move(2, 3, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	frame_one(16, 2, 50, 132, &s);
	TEST_ASSERT_EQUAL_INT32(132, s.y);

	pax_gone(0);
	pax_gone(1);
	frame_one(16, 2, 50, 100, &s);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_move_mid_walk_retargets_from_the_drawn_position(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 140, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	pax_move(0, 140, GUI_STAGE_PASSPORT, 0);
	frame_one(0, 0, EX, 100, &s);
	for (int32_t k = 0; k < 10; k++) {
		frame_one(10, 0, EX, 100, &s);
	}
	TEST_ASSERT_EQUAL_INT32(220, s.y);				// 100 ms into a 250 ms walk of 200 px
	int32_t was_x = s.x;
	int32_t was_y = s.y;

	// Passport service ended first: on to security, one hop from where it walks to (two from
	// where it was tracked before), so it keeps walking from where it is drawn
	pax_move(0, 140, GUI_STAGE_SECURITY, 0);
	frame_one(4, 0, 300, 100, &s);
	TEST_ASSERT_INT32_WITHIN(4, was_x, s.x);
	TEST_ASSERT_INT32_WITHIN(4, was_y, s.y);
	TEST_ASSERT_TRUE(s.gait > 0u);
	TEST_ASSERT_TRUE(s.back);

	// sqrt(200^2 + 120^2) = 233 px: a fresh 250 ms walk
	for (int32_t k = 0; k < 24; k++) {
		frame_one(10, 0, 300, 100, &s);
		TEST_ASSERT_TRUE(s.gait > 0u);
	}
	frame_one(10, 0, 300, 100, &s);
	TEST_ASSERT_EQUAL_INT32(300, s.x);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_queue_shift_mid_walk_keeps_walking(void) {
	gui_anim_sprite_t s = {0};

	pax_move(1, 7, GUI_STAGE_CHECKIN, 0);			// head
	frame_empty(16);
	pax_move(0, 140, GUI_STAGE_CHECKIN, 0);			// new: walks in to the second slot
	TEST_ASSERT_EQUAL_INT32(1, gui_store_pax_position(&store, 0));
	frame_one(0, 0, EX, 116, &s);
	for (int32_t k = 0; k < 5; k++) {
		frame_one(10, 0, EX, 116, &s);
	}
	int32_t was_y = s.y;

	// The head leaves mid-walk: the target moves one slot up, the walk carries on from here
	pax_gone(1);
	frame_one(4, 0, EX, 100, &s);
	TEST_ASSERT_INT32_WITHIN(4, was_y, s.y);
	TEST_ASSERT_TRUE(s.gait > 0u);
	for (int32_t k = 0; k < 30; k++) {
		frame_one(10, 0, EX, 100, &s);
	}
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_jump_of_two_stages_snaps(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_CHECKIN, 0);
	frame_empty(16);
	frame_one(16, 0, 50, 100, &s);

	pax_move(0, 1, GUI_STAGE_SECURITY, 2);
	frame_one(16, 0, 200, 150, &s);
	TEST_ASSERT_EQUAL_INT32(200, s.x);
	TEST_ASSERT_EQUAL_INT32(150, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_head_leaving_by_one_hop_becomes_a_ghost(void) {
	gui_anim_sprite_t s = {0};
	int32_t x = 0;
	int32_t y = 0;
	uint8_t alpha = 0;
	uint8_t gait = 0;

	pax_move(0, 5, GUI_STAGE_SECURITY, 1);
	store.pax[0].slot = 2;
	store.pax[0].missed = true;
	frame_empty(16);
	frame_one(16, 0, 200, 120, &s);

	// To the lounge: the security view no longer places it
	pax_move(0, 5, GUI_STAGE_LOUNGE, 1);
	frame_empty(16);
	const gui_ghost_t* ghost = ghost_of(5);
	TEST_ASSERT_NOT_NULL(ghost);
	TEST_ASSERT_EQUAL_INT32(1, ghosts_alive());
	TEST_ASSERT_EQUAL_UINT8(2, ghost->slot);
	TEST_ASSERT_TRUE(ghost->missed);

	gui_anim_ghost_pose(ghost, &x, &y, &alpha, &gait);
	TEST_ASSERT_EQUAL_INT32(200, x);
	TEST_ASSERT_EQUAL_INT32(120, y);
	TEST_ASSERT_EQUAL_UINT8(255, alpha);
	TEST_ASSERT_TRUE(gait > 0u);

	frame_empty(90);
	gui_anim_ghost_pose(ghost, &x, &y, &alpha, &gait);
	TEST_ASSERT_EQUAL_INT32(200, x);
	TEST_ASSERT_EQUAL_INT32(112, y);
	TEST_ASSERT_UINT8_WITHIN(1, 127, alpha);
	uint8_t gait_90 = gait;

	frame_empty(70);
	gui_anim_ghost_pose(ghost, &x, &y, &alpha, &gait);
	TEST_ASSERT_TRUE(gait > 0u);
	TEST_ASSERT_TRUE(gait != gait_90);				// alternates every 70 ms

	// End of life: one tile up, transparent
	gui_ghost_t end = *ghost;
	end.age_ms = GUI_ANIM_GHOST_MS;
	gui_anim_ghost_pose(&end, &x, &y, &alpha, &gait);
	TEST_ASSERT_EQUAL_INT32(104, y);
	TEST_ASSERT_EQUAL_UINT8(0, alpha);

	frame_empty(19);								// 179 ms
	TEST_ASSERT_EQUAL_INT32(1, ghosts_alive());
	frame_empty(1);									// 180 ms
	TEST_ASSERT_EQUAL_INT32(0, ghosts_alive());
}

static void test_removal_from_the_head_becomes_a_ghost(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 9, GUI_STAGE_BOARDING, 3);
	frame_empty(16);
	frame_one(16, 0, 400, 120, &s);

	pax_gone(0);									// boarded
	frame_empty(16);
	TEST_ASSERT_NOT_NULL(ghost_of(9));
}

static void test_no_ghost_off_the_head_or_by_two_hops(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_SECURITY, 0);
	pax_move(1, 2, GUI_STAGE_SECURITY, 0);
	pax_move(2, 3, GUI_STAGE_SECURITY, 1);
	pax_move(3, 4, GUI_STAGE_SECURITY, 2);
	frame_empty(16);
	gui_anim_frame(&anim, &store, 16);
	place(0, 0, 100, &s);
	place(1, 0, 116, &s);
	place(2, 128, 100, &s);
	place(3, 256, 100, &s);
	gui_anim_finish(&anim, &store);

	pax_move(1, 2, GUI_STAGE_LOUNGE, 0);			// one hop, but from the second slot
	pax_move(2, 3, GUI_STAGE_BOARDING, 1);			// from the head, but two hops
	gui_anim_frame(&anim, &store, 16);
	place(0, 0, 100, &s);
	gui_anim_finish(&anim, &store);					// 3 is not placed but has not moved
	TEST_ASSERT_EQUAL_INT32(0, ghosts_alive());
}

static void test_reset_view_snaps_everyone(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 140, GUI_STAGE_CHECKIN, 0);
	pax_move(1, 2, GUI_STAGE_SECURITY, 0);
	frame_empty(16);
	frame_one(16, 1, 0, 100, &s);
	pax_move(0, 140, GUI_STAGE_PASSPORT, 0);
	pax_move(1, 2, GUI_STAGE_LOUNGE, 0);
	frame_one(10, 0, EX, 100, &s);					// walking in; 1 leaves as a ghost
	TEST_ASSERT_TRUE(s.gait > 0u);
	TEST_ASSERT_EQUAL_INT32(1, ghosts_alive());

	gui_anim_reset_view(&anim);
	TEST_ASSERT_EQUAL_INT32(0, ghosts_alive());
	frame_one(10, 0, EX, 100, &s);
	TEST_ASSERT_EQUAL_INT32(EX, s.x);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);
}

static void test_reset_view_snaps_a_passenger_that_moved_in_the_same_frame(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 5, GUI_STAGE_CHECKIN, 3);
	frame_empty(16);
	frame_one(16, 0, 50, 100, &s);
	TEST_ASSERT_EQUAL_INT32(50, s.x);

	// A lane change (one hop) and a view switch before the next frame
	pax_move(0, 5, GUI_STAGE_CHECKIN, 4);
	gui_anim_reset_view(&anim);
	frame_one(16, 0, 66, 100, &s);
	TEST_ASSERT_EQUAL_INT32(66, s.x);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);

	// Only that frame: the next move walks again
	pax_move(0, 5, GUI_STAGE_CHECKIN, 5);
	frame_one(16, 0, 82, 100, &s);
	TEST_ASSERT_TRUE(s.x < 82);
	TEST_ASSERT_TRUE(s.gait > 0u);
}

static void test_passenger_first_learnt_from_a_snapshot_snaps(void) {
	gui_anim_sprite_t s = {0};

	// Check-in is one hop from outside, but nobody saw it arrive
	pax_move(0, 5, GUI_STAGE_CHECKIN, 3);
	store.pax[0].from_snapshot = true;
	frame_one(16, 0, 50, 100, &s);
	TEST_ASSERT_EQUAL_INT32(50, s.x);
	TEST_ASSERT_EQUAL_INT32(100, s.y);
	TEST_ASSERT_EQUAL_UINT8(0, s.gait);

	// Created by PASSENGER_CREATED and routed in the same frame: still walks in
	pax_move(1, 6, GUI_STAGE_CHECKIN, 4);
	gui_anim_frame(&anim, &store, 0);
	place(0, 50, 100, &s);
	place(1, 66, 100, &s);
	gui_anim_finish(&anim, &store);
	TEST_ASSERT_EQUAL_INT32(EX, s.x);
	TEST_ASSERT_EQUAL_INT32(EY, s.y);
	TEST_ASSERT_TRUE(s.gait > 0u);
}

static void test_missed_flash_lasts_600_ms(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_SECURITY, 0);
	frame_empty(16);
	frame_one(16, 0, 0, 100, &s);
	TEST_ASSERT_FALSE(s.flash);

	store.pax[0].missed = true;
	frame_one(100, 0, 0, 100, &s);
	TEST_ASSERT_TRUE(s.flash);
	for (int32_t k = 0; k < 5; k++) {
		frame_one(100, 0, 0, 100, &s);
		TEST_ASSERT_TRUE(s.flash);					// 100 .. 500 ms
	}
	frame_one(100, 0, 0, 100, &s);
	TEST_ASSERT_FALSE(s.flash);						// 600 ms
	frame_one(100, 0, 0, 100, &s);
	TEST_ASSERT_FALSE(s.flash);

	// First seen already missed (snapshot): no flash
	pax_move(1, 2, GUI_STAGE_SECURITY, 1);
	store.pax[1].missed = true;
	frame_one(16, 1, 128, 100, &s);
	TEST_ASSERT_FALSE(s.flash);
}

static void test_slot_reused_in_the_same_frame(void) {
	gui_anim_sprite_t s = {0};

	pax_move(0, 1, GUI_STAGE_SECURITY, 0);
	frame_empty(16);
	frame_one(16, 0, 0, 100, &s);

	// Passenger 1 leaves from the head and a new passenger 2 takes its store slot and walks in
	pax_gone(0);
	pax_move(0, 2, GUI_STAGE_CHECKIN, 0);
	frame_one(0, 0, 50, 100, &s);
	TEST_ASSERT_EQUAL_INT32(EX, s.x);
	TEST_ASSERT_EQUAL_INT32(EY, s.y);
	TEST_ASSERT_TRUE(s.gait > 0u);
	const gui_ghost_t* ghost = ghost_of(1);
	TEST_ASSERT_NOT_NULL(ghost);
	TEST_ASSERT_TRUE(ghost->x < 0.5f);
	TEST_ASSERT_TRUE(ghost->y > 99.5f);
	TEST_ASSERT_TRUE(ghost->y < 100.5f);
	TEST_ASSERT_EQUAL_UINT16(2, anim.rec[0].pax_id);
}

static void test_ghost_pool_is_bounded(void) {
	gui_anim_sprite_t s = {0};
	int32_t attempts = 0;

	// Frames of 0 ms, so no ghost ages out: 34 head exits per round, 170 in all
	for (uint16_t rnd = 0; rnd < 5u; rnd++) {
		int32_t i = 0;
		for (uint8_t st = 0; st < (uint8_t)GUI_STAGE_COUNT; st++) {
			for (uint8_t l = 0; l < gui_store_stage_lanes(st); l++) {
				pax_move(i, (uint16_t)((rnd * 100u) + (uint16_t)i), st, l);
				i++;
			}
		}
		gui_anim_frame(&anim, &store, 0);
		for (int32_t k = 0; k < i; k++) {
			place(k, k * 16, 100, &s);
		}
		gui_anim_finish(&anim, &store);

		for (int32_t k = 0; k < i; k++) {
			pax_gone(k);
		}
		frame_empty(0);
		attempts += i;
	}

	TEST_ASSERT_EQUAL_INT32(170, attempts);
	TEST_ASSERT_EQUAL_INT32(GUI_MAX_GHOSTS, ghosts_alive());
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_hops_table);
	RUN_TEST(test_ease_out);
	RUN_TEST(test_first_placement_snaps);
	RUN_TEST(test_one_hop_walks_in_from_the_entrance);
	RUN_TEST(test_walk_down_faces_front_and_short_walk_is_clamped);
	RUN_TEST(test_lane_change_walks_horizontally);
	RUN_TEST(test_queue_shift_by_one_eases);
	RUN_TEST(test_pitch_change_eases_like_a_slot_shift);
	RUN_TEST(test_queue_shift_by_two_snaps);
	RUN_TEST(test_move_mid_walk_retargets_from_the_drawn_position);
	RUN_TEST(test_queue_shift_mid_walk_keeps_walking);
	RUN_TEST(test_jump_of_two_stages_snaps);
	RUN_TEST(test_head_leaving_by_one_hop_becomes_a_ghost);
	RUN_TEST(test_removal_from_the_head_becomes_a_ghost);
	RUN_TEST(test_no_ghost_off_the_head_or_by_two_hops);
	RUN_TEST(test_reset_view_snaps_everyone);
	RUN_TEST(test_reset_view_snaps_a_passenger_that_moved_in_the_same_frame);
	RUN_TEST(test_passenger_first_learnt_from_a_snapshot_snaps);
	RUN_TEST(test_missed_flash_lasts_600_ms);
	RUN_TEST(test_slot_reused_in_the_same_frame);
	RUN_TEST(test_ghost_pool_is_bounded);
	return UNITY_END();
}

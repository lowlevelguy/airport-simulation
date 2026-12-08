"""The surrogate's discrete-event core, compiled with numba.

A time-ordered event heap, no threads, no real-time clock. It reproduces the passenger side of the
C simulator (src/backend/stages) on the stochastic model of the iteration 1 plan:

- Check-in (open T-180 to T-60) draws its 12 lanes (SDD-04) from one pool: each lane is assigned
  to one flight and only that flight's passengers join it, and the assignment is the allocation
  decision, changed every minute. Passport control (6 shared lanes) and security (4 shared
  lanes) always have every lane open. A passenger joins the lane with the fewest passengers
  QUEUED, ignoring the one in service, ties to the lowest index
  (router_policy_least_populated_lane()). Only lanes that are open take passengers.
- A check-in server that takes a passenger after T-60 sends it away: missed at check-in. A
  passenger in service at the deadline finishes (SDD-08).
- Security clears a passenger into its flight's gate waiting area, or, once the gate has closed,
  marks it missed at the gate.
- At T-50 the waiting area is shuffled; from then on the gate feeder moves the head of the area to
  the boarding lane at the pull times drawn in the scenario, until the gate closes. At the close
  the feeder makes one last pull (the C feeder clamps its last wake-up to the close), and the
  passengers left in the area miss the flight.
- The boarding lane serves from T-40 until the gate closes; a passenger taken from it after the
  close misses the flight, one in service at the close boards.
- The gate closes at T-15, or later when held (gate-hold decisions, one minute at a time, up to
  the maximum hold). A flight releases its check-in group and gate when its gate closes.

Lane staffing: passport control and security each have an open count k. Lanes 0..k-1 of the
stage take passengers; the others take none but serve what they hold, and close when they have
drained. A check-in lane that loses its assignment likewise serves what it holds, then returns
to the pool. A lane is "staffed" while it is open or draining (reported, not charged: the lanes
are a fixed pool, so using them costs nothing extra).

State lives in one State jitclass of numpy arrays (scalars in the SF and SI arrays). Functions
that take a jitclass cannot be cached on disk, so each process compiles the core once (about 20 s).
"""

import numpy as np
from numba import float64, int64, njit
from numba.experimental import jitclass

from .params import (BOARDING, CHECKIN, CHECKIN_LANES, DEFAULT_LANES_PER_FLIGHT, GROUPS,
                     LANE_BOARDING0, LANE_CHECKIN0, LANE_PASSPORT0, LANE_SECURITY0, LANES,
                     P_BRD_OPEN, P_CI_CLOSE, P_CI_OPEN, P_GATE_CLOSE, P_LINEUP, P_MAX_HOLD,
                     PASSPORT, PASSPORT_LANES, SECURITY, SECURITY_LANES, UNIT_PASSPORT,
                     UNIT_SECURITY, UNITS)

INF = np.inf

# Passenger states
PS_PENDING, PS_QUEUED, PS_SERVICE, PS_AREA, PS_BOARDED, PS_MISSED_CI, PS_MISSED_GATE = range(7)

# Where a flight's passengers are (f_loc columns)
LOC_CHECKIN, LOC_PASSPORT, LOC_SECURITY, LOC_AREA, LOC_BOARDING, LOC_BOARDED = range(6)

# Flight phases
FP_WAITING, FP_CHECKIN, FP_CI_CLOSED, FP_CLOSED = range(4)

# Flight counters (f_cnt columns)
FC_ARRIVED, FC_CHECKED_IN, FC_BOARDED, FC_MISSED_CI, FC_MISSED_GATE, FC_HOLD, FC_ABOARD, \
    FC_MISSED_FINAL, FC_UPSTREAM_AT_CLOSE = range(9)
FC_LEN = 9

# Heap events, in their order of priority at equal times. A flight's activation goes last: a
# gate held to the maximum closes at the instant the flight four places later may open check-in
# (scenario.py), and must free its group first
EV_SVC_END, EV_PULL, EV_CI_CLOSE, EV_LINEUP, EV_BRD_OPEN, EV_GATE_DUE, EV_ACTIVATE = range(7)

# Event log types (written when logging is on, see docs/ml/event-log.md)
LG_CHECKIN_OPEN, LG_CHECKIN_CLOSE, LG_LINEUP, LG_BOARDING_OPEN, LG_GATE_CLOSE, LG_GATE_HOLD, \
    LG_ARRIVE, LG_ENQUEUE, LG_SERVICE_START, LG_SERVICE_END, LG_GATE_AREA, LG_BOARDED, \
    LG_MISSED_CHECKIN, LG_MISSED_GATE = range(14)

# Scalar slots
SF_NOW, SF_END, SF_DELAY = range(3)
SF_LEN = 3
SI_NPAX, SI_NFLIGHTS, SI_ARR_PTR, SI_HSIZE, SI_SEQ, SI_PEND_F, SI_DONE, SI_LOG_ON, SI_LOG_N, \
    SI_GATE_EXT, SI_MISS_CI, SI_MISS_GATE, SI_MISS_UP, SI_BOARDED = range(14)
SI_LEN = 14

# run_until() results
RUN_REACHED, RUN_GATE_DECISION, RUN_DONE = range(3)

_SEQ_BITS = 40


_F1 = float64[::1]
_I1 = int64[::1]
_F2 = float64[:, ::1]
_I2 = int64[:, ::1]

_STATE_SPEC = [
    ("prm", _F1),             # model parameters (params.PARAMS layout)
    ("sf", _F1),              # float scalars
    ("si", _I1),              # integer scalars
    ("f_T", _F1),
    ("f_N", _I1),
    ("f_group", _I1),
    ("f_phase", _I1),
    ("f_pulls", _F2),         # [flight, k]
    ("f_pull_i", _I1),        # next pull index
    ("f_last_pull", _F1),     # time of the last pull
    ("f_area", _I2),          # [flight, slot] gate waiting area, head to tail
    ("f_area_head", _I1),
    ("f_area_len", _I1),
    ("f_loc", _I2),           # [flight, LOC_*]
    ("f_cnt", _I2),           # [flight, FC_*]
    ("p_flight", _I1),
    ("p_arr", _F1),
    ("p_svc", _F2),           # [passenger, stage]
    ("p_key", _F1),
    ("p_state", _I1),
    ("p_lane", _I1),
    ("p_enq", _F1),           # time it joined its current queue
    ("l_stage", _I1),
    ("l_unit", _I1),          # staffing unit, -1 for boarding lanes
    ("l_rank", _I1),          # index within the unit
    ("l_q", _I2),             # [lane, slot] ring buffer of passengers
    ("l_head", _I1),
    ("l_len", _I1),
    ("l_busy", _I1),          # passenger in service, -1 when idle
    ("l_open", _I1),          # 1 when it takes passengers
    ("l_flight", _I1),        # check-in lanes: the flight the lane is assigned to, -1 unassigned
    ("l_wait", _F1),          # integral of queue length (passenger-seconds)
    ("l_staffed", _F1),       # integral of staffed time (lane-seconds)
    ("l_tlast", _F1),
    ("l_maxlen", _I1),
    ("l_served", _I1),        # passengers whose service started
    ("l_wait_sum", _F1),      # their total wait before service, seconds
    ("u_k", _I1),
    ("g_flight", _I1),        # flight holding each group, -1 when free
    ("h_t", _F1),
    ("h_key", _I1),           # priority << _SEQ_BITS | sequence
    ("h_type", _I1),
    ("h_arg", _I1),
    ("lg_t", _F1),
    ("lg_type", _I1),
    ("lg_pax", _I1),
    ("lg_flight", _I1),
    ("lg_lane", _I1),
]


@jitclass(_STATE_SPEC)
class State:
    """One episode's simulation state (fields filled by new_state()). A jitclass is passed by
    reference: a named tuple of arrays was 15 times slower (every call counted 50 references)."""

    def __init__(self):
        pass


def new_state(prm, f_T, f_N, f_pulls, p_flight, p_arr, p_svc, p_key, gate_external, log):
    """Allocates and initialises a State for one episode (Python side)."""
    n_f = len(f_T)
    n_p = len(p_flight)
    qcap = max(n_p, 1)
    area_cap = int(max(f_N.max() if n_f else 1, 1))
    heap_cap = 8 * n_f + 4 * LANES + 16
    log_cap = 16 * n_p + 8 * n_f + 16 if log else 1

    l_stage = np.empty(LANES, np.int64)
    l_unit = np.empty(LANES, np.int64)
    l_rank = np.empty(LANES, np.int64)
    for lane in range(LANES):
        if lane < LANE_PASSPORT0:
            l_stage[lane] = CHECKIN
            l_unit[lane] = -1                   # pooled lanes: assignment is l_flight, not a unit
            l_rank[lane] = 0
        elif lane < LANE_SECURITY0:
            l_stage[lane] = PASSPORT
            l_unit[lane] = UNIT_PASSPORT
            l_rank[lane] = lane - LANE_PASSPORT0
        elif lane < LANE_BOARDING0:
            l_stage[lane] = SECURITY
            l_unit[lane] = UNIT_SECURITY
            l_rank[lane] = lane - LANE_SECURITY0
        else:
            l_stage[lane] = BOARDING
            l_unit[lane] = -1
            l_rank[lane] = 0

    u_k = np.zeros(UNITS, np.int64)
    u_k[UNIT_PASSPORT] = PASSPORT_LANES
    u_k[UNIT_SECURITY] = SECURITY_LANES

    l_open = np.zeros(LANES, np.int64)
    l_open[LANE_PASSPORT0:LANE_BOARDING0] = 1      # shared stages: all open (current behaviour)

    si = np.zeros(SI_LEN, np.int64)
    si[SI_NPAX] = n_p
    si[SI_NFLIGHTS] = n_f
    si[SI_PEND_F] = -1
    si[SI_LOG_ON] = 1 if log else 0
    si[SI_GATE_EXT] = 1 if gate_external else 0

    fields = dict(
        prm=np.asarray(prm, np.float64), sf=np.zeros(SF_LEN), si=si,
        f_T=np.asarray(f_T, np.float64), f_N=np.asarray(f_N, np.int64),
        f_group=np.full(n_f, -1, np.int64), f_phase=np.zeros(n_f, np.int64),
        f_pulls=np.ascontiguousarray(f_pulls, np.float64), f_pull_i=np.zeros(n_f, np.int64),
        f_last_pull=np.full(n_f, -INF), f_area=np.zeros((n_f, area_cap), np.int64),
        f_area_head=np.zeros(n_f, np.int64), f_area_len=np.zeros(n_f, np.int64),
        f_loc=np.zeros((n_f, 6), np.int64), f_cnt=np.zeros((n_f, FC_LEN), np.int64),
        p_flight=np.asarray(p_flight, np.int64), p_arr=np.asarray(p_arr, np.float64),
        p_svc=np.ascontiguousarray(p_svc, np.float64), p_key=np.asarray(p_key, np.float64),
        p_state=np.zeros(n_p, np.int64), p_lane=np.full(n_p, -1, np.int64),
        p_enq=np.zeros(n_p),
        l_stage=l_stage, l_unit=l_unit, l_rank=l_rank,
        l_q=np.zeros((LANES, qcap), np.int64), l_head=np.zeros(LANES, np.int64),
        l_len=np.zeros(LANES, np.int64), l_busy=np.full(LANES, -1, np.int64),
        l_open=l_open, l_flight=np.full(LANES, -1, np.int64),
        l_wait=np.zeros(LANES), l_staffed=np.zeros(LANES),
        l_tlast=np.zeros(LANES), l_maxlen=np.zeros(LANES, np.int64),
        l_served=np.zeros(LANES, np.int64), l_wait_sum=np.zeros(LANES),
        u_k=u_k, g_flight=np.full(GROUPS, -1, np.int64),
        h_t=np.zeros(heap_cap), h_key=np.zeros(heap_cap, np.int64),
        h_type=np.zeros(heap_cap, np.int64), h_arg=np.zeros(heap_cap, np.int64),
        lg_t=np.zeros(log_cap), lg_type=np.zeros(log_cap, np.int64),
        lg_pax=np.zeros(log_cap, np.int64), lg_flight=np.zeros(log_cap, np.int64),
        lg_lane=np.zeros(log_cap, np.int64),
    )
    s = State()
    for name, value in fields.items():
        setattr(s, name, value)
    schedule_flights(s)
    return s


# ---------------------------------------------------------------------------------------------
# Event heap

@njit
def _less(s, i, j):
    if s.h_t[i] != s.h_t[j]:
        return s.h_t[i] < s.h_t[j]
    return s.h_key[i] < s.h_key[j]


@njit
def _swap(s, i, j):
    t = s.h_t[i]
    s.h_t[i] = s.h_t[j]
    s.h_t[j] = t
    k = s.h_key[i]
    s.h_key[i] = s.h_key[j]
    s.h_key[j] = k
    k = s.h_type[i]
    s.h_type[i] = s.h_type[j]
    s.h_type[j] = k
    k = s.h_arg[i]
    s.h_arg[i] = s.h_arg[j]
    s.h_arg[j] = k


@njit
def push(s, t, ev, arg):
    n = s.si[SI_HSIZE]
    s.h_t[n] = t
    s.h_key[n] = (ev << _SEQ_BITS) | s.si[SI_SEQ]
    s.h_type[n] = ev
    s.h_arg[n] = arg
    s.si[SI_SEQ] += 1
    s.si[SI_HSIZE] = n + 1
    i = n
    while i > 0:
        parent = (i - 1) // 2
        if _less(s, i, parent):
            _swap(s, i, parent)
            i = parent
        else:
            break


@njit
def _pop(s):
    """Removes the earliest event; returns its slot (moved to the end of the heap)."""
    n = s.si[SI_HSIZE] - 1
    _swap(s, 0, n)
    s.si[SI_HSIZE] = n
    i = 0
    while True:
        left = 2 * i + 1
        right = left + 1
        best = i
        if left < n and _less(s, left, best):
            best = left
        if right < n and _less(s, right, best):
            best = right
        if best == i:
            break
        _swap(s, i, best)
        i = best
    return n


# ---------------------------------------------------------------------------------------------
# Bookkeeping

@njit
def log(s, ev, pax, flight, lane):
    if s.si[SI_LOG_ON] == 0:
        return
    n = s.si[SI_LOG_N]
    if n < len(s.lg_t):
        s.lg_t[n] = s.sf[SF_NOW]
        s.lg_type[n] = ev
        s.lg_pax[n] = pax
        s.lg_flight[n] = flight
        s.lg_lane[n] = lane
        s.si[SI_LOG_N] = n + 1


@njit
def touch(s, lane):
    """Integrates the lane's queue length and staffed time up to now. Call before any change."""
    now = s.sf[SF_NOW]
    dt = now - s.l_tlast[lane]
    if dt > 0.0:
        s.l_wait[lane] += s.l_len[lane] * dt
        if s.l_open[lane] == 1 or s.l_busy[lane] >= 0 or s.l_len[lane] > 0:
            s.l_staffed[lane] += dt
    s.l_tlast[lane] = now


@njit
def touch_all(s):
    for lane in range(LANES):
        touch(s, lane)


@njit
def _unit_lanes(unit):
    if unit == UNIT_PASSPORT:
        return LANE_PASSPORT0, PASSPORT_LANES
    return LANE_SECURITY0, SECURITY_LANES


@njit
def _lane_open_rule(s, lane):
    """Whether a lane should take passengers, from its unit's open count and its flight window."""
    unit = s.l_unit[lane]
    if unit < 0:
        return 0
    if s.l_rank[lane] >= s.u_k[unit]:
        return 0
    if unit < GROUPS:
        f = s.g_flight[unit]
        if f < 0 or s.f_phase[f] != FP_CHECKIN:
            return 0
    return 1


@njit
def refresh_unit(s, unit):
    first, count = _unit_lanes(unit)
    for lane in range(first, first + count):
        want = _lane_open_rule(s, lane)
        if want != s.l_open[lane]:
            touch(s, lane)
            s.l_open[lane] = want


@njit
def set_open(s, unit, k):
    """Sets a shared stage's open count (clamped to 1..lanes)."""
    _, top = _unit_lanes(unit)
    if k < 1:
        k = 1
    if k > top:
        k = top
    s.u_k[unit] = k
    refresh_unit(s, unit)


@njit
def _release_idle(s):
    """Returns closed, idle, empty check-in lanes to the pool."""
    for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
        if (s.l_flight[lane] >= 0 and s.l_open[lane] == 0 and s.l_busy[lane] < 0
                and s.l_len[lane] == 0):
            touch(s, lane)
            s.l_flight[lane] = -1


@njit
def set_allocation(s, counts):
    """Sets how many pooled check-in lanes each group slot's flight has open: counts[g].

    A flight in its check-in window keeps at least one lane. Shrinking closes the surplus lanes
    (the busiest first); they keep their flight and drain what they hold, then return to the pool
    here. Growing takes free pool lanes; a lane still draining cannot be taken mid-queue, so a
    flight may briefly have fewer than asked and gets them at the next decision.
    """
    for g in range(GROUPS):
        f = s.g_flight[g]
        desired = 0
        if f >= 0 and s.f_phase[f] == FP_CHECKIN:
            desired = int(counts[g])
            if desired < 1:
                desired = 1
            if desired > CHECKIN_LANES:
                desired = CHECKIN_LANES
        opened = 0
        for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
            if s.l_flight[lane] == f and s.l_open[lane] == 1:
                opened += 1
        while opened > desired:
            pick, pick_score = -1, -1
            for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
                if s.l_flight[lane] == f and s.l_open[lane] == 1:
                    score = 2 * s.l_len[lane] + (1 if s.l_busy[lane] >= 0 else 0)
                    if score >= pick_score:
                        pick, pick_score = lane, score
            touch(s, pick)
            s.l_open[pick] = 0
            opened -= 1
    _release_idle(s)
    for g in range(GROUPS):
        f = s.g_flight[g]
        if f < 0 or s.f_phase[f] != FP_CHECKIN:
            continue
        desired = int(counts[g])
        if desired < 1:
            desired = 1
        opened = 0
        for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
            if s.l_flight[lane] == f and s.l_open[lane] == 1:
                opened += 1
        for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
            if opened >= desired:
                break
            if s.l_flight[lane] < 0:
                touch(s, lane)
                s.l_flight[lane] = f
                s.l_open[lane] = 1
                opened += 1


# ---------------------------------------------------------------------------------------------
# Passenger movement

@njit
def _enqueue(s, lane, p):
    touch(s, lane)
    cap = s.l_q.shape[1]
    s.l_q[lane, (s.l_head[lane] + s.l_len[lane]) % cap] = p
    s.l_len[lane] += 1
    if s.l_len[lane] > s.l_maxlen[lane]:
        s.l_maxlen[lane] = s.l_len[lane]
    s.p_lane[p] = lane
    s.p_state[p] = PS_QUEUED
    s.p_enq[p] = s.sf[SF_NOW]
    log(s, LG_ENQUEUE, p, s.p_flight[p], lane)
    try_start(s, lane)


@njit
def _dequeue(s, lane):
    touch(s, lane)
    cap = s.l_q.shape[1]
    p = s.l_q[lane, s.l_head[lane]]
    s.l_head[lane] = (s.l_head[lane] + 1) % cap
    s.l_len[lane] -= 1
    return p


@njit
def _route(s, first, count, p):
    """Least-populated open lane among first..first+count-1 (queue only, ties to the lowest)."""
    best = -1
    best_len = 0
    for lane in range(first, first + count):
        if s.l_open[lane] == 1 and (best < 0 or s.l_len[lane] < best_len):
            best = lane
            best_len = s.l_len[lane]
    if best < 0:
        best = first            # unreachable: a unit always has an open lane while in use
    _enqueue(s, best, p)


@njit
def _miss(s, p, at_checkin):
    f = s.p_flight[p]
    if at_checkin:
        s.p_state[p] = PS_MISSED_CI
        s.f_cnt[f, FC_MISSED_CI] += 1
        s.si[SI_MISS_CI] += 1
        log(s, LG_MISSED_CHECKIN, p, f, s.p_lane[p])
    else:
        s.p_state[p] = PS_MISSED_GATE
        s.f_cnt[f, FC_MISSED_GATE] += 1
        s.si[SI_MISS_GATE] += 1
        log(s, LG_MISSED_GATE, p, f, s.p_lane[p])


@njit
def try_start(s, lane):
    """An idle server takes the head of its queue, as lane_take_passenger() and the stage
    servers do: it sends away a passenger whose window has passed and waits for one that opens
    later (boarding before T-40)."""
    while s.l_busy[lane] < 0 and s.l_len[lane] > 0:
        p = s.l_q[lane, s.l_head[lane]]
        f = s.p_flight[p]
        stage = s.l_stage[lane]
        now = s.sf[SF_NOW]
        if stage == CHECKIN and now > s.f_T[f] - s.prm[P_CI_CLOSE]:
            _dequeue(s, lane)
            s.f_loc[f, LOC_CHECKIN] -= 1
            _miss(s, p, True)
            continue
        if stage == BOARDING:
            if s.f_phase[f] == FP_CLOSED:
                _dequeue(s, lane)
                s.f_loc[f, LOC_BOARDING] -= 1
                _miss(s, p, False)
                continue
            if now < s.f_T[f] - s.prm[P_BRD_OPEN]:
                return          # served from T-40 (EV_BRD_OPEN)
        _dequeue(s, lane)
        s.l_busy[lane] = p
        s.p_state[p] = PS_SERVICE
        s.l_served[lane] += 1
        s.l_wait_sum[lane] += now - s.p_enq[p]
        log(s, LG_SERVICE_START, p, f, lane)
        push(s, now + s.p_svc[p, stage], EV_SVC_END, lane)


@njit
def _service_end(s, lane):
    touch(s, lane)
    p = s.l_busy[lane]
    s.l_busy[lane] = -1
    f = s.p_flight[p]
    stage = s.l_stage[lane]
    log(s, LG_SERVICE_END, p, f, lane)
    if stage == CHECKIN:
        s.f_loc[f, LOC_CHECKIN] -= 1
        s.f_loc[f, LOC_PASSPORT] += 1
        s.f_cnt[f, FC_CHECKED_IN] += 1
        _route(s, LANE_PASSPORT0, PASSPORT_LANES, p)
    elif stage == PASSPORT:
        s.f_loc[f, LOC_PASSPORT] -= 1
        s.f_loc[f, LOC_SECURITY] += 1
        _route(s, LANE_SECURITY0, SECURITY_LANES, p)
    elif stage == SECURITY:
        s.f_loc[f, LOC_SECURITY] -= 1
        s.p_lane[p] = -1
        if s.f_phase[f] == FP_CLOSED:
            _miss(s, p, False)
        else:
            s.f_area[f, s.f_area_head[f] + s.f_area_len[f]] = p
            s.f_area_len[f] += 1
            s.f_loc[f, LOC_AREA] += 1
            s.p_state[p] = PS_AREA
            log(s, LG_GATE_AREA, p, f, -1)
    else:
        s.f_loc[f, LOC_BOARDING] -= 1
        s.f_loc[f, LOC_BOARDED] += 1
        s.f_cnt[f, FC_BOARDED] += 1
        s.si[SI_BOARDED] += 1
        s.p_state[p] = PS_BOARDED
        log(s, LG_BOARDED, p, f, lane)
    try_start(s, lane)


@njit
def _route_checkin(s, f, p):
    """The flight's least-queued open pool lane. A flight mid-window always has an open lane (the
    allocation keeps at least one); the fallbacks cover the minute between a flight's check-in
    opening and the next allocation decision."""
    best, best_len = -1, 0
    for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
        if (s.l_flight[lane] == f and s.l_open[lane] == 1
                and (best < 0 or s.l_len[lane] < best_len)):
            best, best_len = lane, s.l_len[lane]
    if best < 0:
        _release_idle(s)
        for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
            if s.l_flight[lane] < 0:
                touch(s, lane)
                s.l_flight[lane] = f
                s.l_open[lane] = 1
                best = lane
                break
    if best < 0:
        for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
            if s.l_flight[lane] == f and (best < 0 or s.l_len[lane] < best_len):
                best, best_len = lane, s.l_len[lane]
    if best < 0:
        best = LANE_CHECKIN0        # unreachable while the pool has a lane to give
    _enqueue(s, best, p)


@njit
def _arrive(s, p):
    f = s.p_flight[p]
    s.f_cnt[f, FC_ARRIVED] += 1
    s.f_loc[f, LOC_CHECKIN] += 1
    log(s, LG_ARRIVE, p, f, -1)
    _route_checkin(s, f, p)


@njit
def _pull(s, f):
    """The gate feeder moves the head of the waiting area to the boarding lane."""
    s.f_last_pull[f] = s.sf[SF_NOW]
    if s.f_area_len[f] == 0:
        return
    p = s.f_area[f, s.f_area_head[f]]
    s.f_area_head[f] += 1
    s.f_area_len[f] -= 1
    s.f_loc[f, LOC_AREA] -= 1
    s.f_loc[f, LOC_BOARDING] += 1
    _enqueue(s, LANE_BOARDING0 + s.f_group[f], p)


@njit
def _activate(s, f):
    g = 0
    while g < GROUPS and s.g_flight[g] >= 0:
        g += 1
    if g == GROUPS:
        raise RuntimeError("more than four flights active: the scenario breaks SDD-04")
    s.g_flight[g] = f
    s.f_group[f] = g
    s.f_phase[f] = FP_CHECKIN
    _release_idle(s)
    given = 0
    for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
        if given >= DEFAULT_LANES_PER_FLIGHT:
            break
        if s.l_flight[lane] < 0:
            touch(s, lane)
            s.l_flight[lane] = f
            s.l_open[lane] = 1
            given += 1
    log(s, LG_CHECKIN_OPEN, -1, f, -1)


@njit
def _lineup(s, f):
    """Shuffles the waiting area (by the passengers' shuffle keys) and starts the feeder."""
    h = s.f_area_head[f]
    n = s.f_area_len[f]
    if n > 1:
        keys = np.empty(n)
        for i in range(n):
            keys[i] = s.p_key[s.f_area[f, h + i]]
        order = np.argsort(keys)
        tmp = s.f_area[f, h:h + n].copy()
        for i in range(n):
            s.f_area[f, h + i] = tmp[order[i]]
    log(s, LG_LINEUP, -1, f, -1)
    if s.f_pulls.shape[1] > 0 and s.f_pulls[f, 0] < INF:
        push(s, s.f_pulls[f, 0], EV_PULL, f)


@njit
def close_gate(s, f):
    """Closes the gate of @p f now: the feeder's last pull, then the waiting area misses."""
    now = s.sf[SF_NOW]
    if s.f_last_pull[f] != now:
        _pull(s, f)
    g = s.f_group[f]
    lane = LANE_BOARDING0 + g
    upstream = s.f_loc[f, LOC_PASSPORT] + s.f_loc[f, LOC_SECURITY]
    s.f_phase[f] = FP_CLOSED
    log(s, LG_GATE_CLOSE, -1, f, -1)
    while s.f_area_len[f] > 0:
        p = s.f_area[f, s.f_area_head[f]]
        s.f_area_head[f] += 1
        s.f_area_len[f] -= 1
        s.f_loc[f, LOC_AREA] -= 1
        _miss(s, p, False)
    # Outcome, known now: one in boarding service boards, everyone else checked in misses
    aboard = s.f_cnt[f, FC_BOARDED]
    if s.l_busy[lane] >= 0 and s.p_flight[s.l_busy[lane]] == f:
        aboard += 1
    s.f_cnt[f, FC_ABOARD] = aboard
    s.f_cnt[f, FC_MISSED_FINAL] = s.f_cnt[f, FC_CHECKED_IN] - aboard
    s.f_cnt[f, FC_UPSTREAM_AT_CLOSE] = upstream
    s.si[SI_MISS_UP] += upstream
    s.sf[SF_DELAY] += s.f_cnt[f, FC_HOLD] * aboard
    try_start(s, lane)          # passengers queued behind a boarding service now miss
    s.g_flight[g] = -1


@njit
def hold_gate(s, f):
    """Holds the gate of @p f one more minute."""
    s.f_cnt[f, FC_HOLD] += 1
    log(s, LG_GATE_HOLD, -1, f, -1)
    push(s, s.sf[SF_NOW] + 60.0, EV_GATE_DUE, f)


@njit
def schedule_flights(s):
    for f in range(s.si[SI_NFLIGHTS]):
        T = s.f_T[f]
        push(s, T - s.prm[P_CI_OPEN], EV_ACTIVATE, f)
        push(s, T - s.prm[P_CI_CLOSE], EV_CI_CLOSE, f)
        push(s, T - s.prm[P_LINEUP], EV_LINEUP, f)
        push(s, T - s.prm[P_BRD_OPEN], EV_BRD_OPEN, f)
        push(s, T - s.prm[P_GATE_CLOSE], EV_GATE_DUE, f)


@njit
def _finish(s):
    touch_all(s)
    s.sf[SF_END] = s.sf[SF_NOW]
    s.si[SI_DONE] = 1


@njit
def run_until(s, t_stop):
    """Processes events up to and including @p t_stop.

    Returns RUN_REACHED (now = t_stop), RUN_GATE_DECISION (now = the gate's due time, SI_PEND_F
    names the flight, decided with hold_gate() or close_gate()) or RUN_DONE.
    """
    if s.si[SI_DONE] == 1:
        return RUN_DONE
    n_p = s.si[SI_NPAX]
    while True:
        # A pull left in the heap when its gate closed is dropped without moving the clock, so
        # the episode ends with its last real event
        while (s.si[SI_HSIZE] > 0 and s.h_type[0] == EV_PULL
               and s.f_phase[s.h_arg[0]] == FP_CLOSED):
            _pop(s)
        ptr = s.si[SI_ARR_PTR]
        ta = s.p_arr[ptr] if ptr < n_p else INF
        th = s.h_t[0] if s.si[SI_HSIZE] > 0 else INF
        if ta == INF and th == INF:
            _finish(s)
            return RUN_DONE
        # At equal times the flight events go first: a flight is active before its passengers
        t_next = ta if ta < th else th
        if t_next > t_stop:
            s.sf[SF_NOW] = t_stop
            return RUN_REACHED
        s.sf[SF_NOW] = t_next
        if ta < th:
            s.si[SI_ARR_PTR] = ptr + 1
            _arrive(s, ptr)
            continue
        slot = _pop(s)
        ev = s.h_type[slot]
        arg = s.h_arg[slot]
        if ev == EV_SVC_END:
            _service_end(s, arg)
        elif ev == EV_PULL:
            f = arg
            if s.f_phase[f] != FP_CLOSED:
                _pull(s, f)
                i = s.f_pull_i[f] + 1
                s.f_pull_i[f] = i
                if i < s.f_pulls.shape[1] and s.f_pulls[f, i] < INF:
                    push(s, s.f_pulls[f, i], EV_PULL, f)
        elif ev == EV_ACTIVATE:
            _activate(s, arg)
        elif ev == EV_CI_CLOSE:
            s.f_phase[arg] = FP_CI_CLOSED
            for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
                if s.l_flight[lane] == arg and s.l_open[lane] == 1:
                    touch(s, lane)
                    s.l_open[lane] = 0
            log(s, LG_CHECKIN_CLOSE, -1, arg, -1)
        elif ev == EV_LINEUP:
            _lineup(s, arg)
        elif ev == EV_BRD_OPEN:
            log(s, LG_BOARDING_OPEN, -1, arg, -1)
            try_start(s, LANE_BOARDING0 + s.f_group[arg])
        elif ev == EV_GATE_DUE:
            f = arg
            if s.si[SI_GATE_EXT] == 1 and s.f_cnt[f, FC_HOLD] < s.prm[P_MAX_HOLD]:
                s.si[SI_PEND_F] = f
                return RUN_GATE_DECISION
            close_gate(s, f)


# ---------------------------------------------------------------------------------------------
# Observations (raw features, in passengers, lanes and minutes; see features.py)

@njit
def _profile_mass(prof, T, a, b):
    """Expected share of a flight's N arriving in [a, b] (absolute seconds) by the profile."""
    total = 0.0
    for i in range(prof.shape[0]):
        lo = T - prof[i, 0]
        hi = T - prof[i, 1]
        x = max(lo, a)
        y = min(hi, b)
        if y > x:
            total += prof[i, 2] * (y - x) / (hi - lo)
    return total


@njit
def obs_checkin(s, prof, g, out):
    """Features of group slot @p g's flight (see features.CHECKIN_FEATURES): the counts over the
    pool lanes assigned to it, its deadline and profile, then whether it is in its check-in
    window (the slots a policy allocates lanes to)."""
    f = s.g_flight[g]
    q = 0
    busy = 0
    opened = 0
    staffed = 0
    for lane in range(LANE_CHECKIN0, LANE_PASSPORT0):
        if f < 0 or s.l_flight[lane] != f:
            continue
        q += s.l_len[lane]
        if s.l_busy[lane] >= 0:
            busy += 1
        if s.l_open[lane] == 1:
            opened += 1
        if s.l_open[lane] == 1 or s.l_busy[lane] >= 0 or s.l_len[lane] > 0:
            staffed += 1
    out[0] = q
    out[1] = busy
    out[2] = opened
    out[3] = staffed
    now = s.sf[SF_NOW]
    if f < 0:
        for i in range(4, 10):
            out[i] = 0.0
        return
    T = s.f_T[f]
    n = s.f_N[f]
    out[4] = max(T - s.prm[P_CI_CLOSE] - now, 0.0) / 60.0
    out[5] = n - s.f_cnt[f, FC_ARRIVED]
    out[6] = n * _profile_mass(prof, T, now, now + 600.0)
    out[7] = n * _profile_mass(prof, T, now, now + 1800.0)
    out[8] = n
    out[9] = 1.0 if s.f_phase[f] == FP_CHECKIN else 0.0


@njit
def obs_gate(s, f, out):
    """Features of flight @p f at a gate-hold decision (see features.GATE_FEATURES)."""
    out[0] = s.f_cnt[f, FC_HOLD]
    out[1] = s.f_loc[f, LOC_PASSPORT]
    out[2] = s.f_loc[f, LOC_SECURITY]
    out[3] = s.f_loc[f, LOC_AREA]
    out[4] = s.f_loc[f, LOC_BOARDING]
    out[5] = s.f_cnt[f, FC_BOARDED]
    out[6] = s.f_N[f]
    out[7] = s.f_cnt[f, FC_CHECKED_IN]
    q = 0.0
    for lane in range(LANE_PASSPORT0, LANE_PASSPORT0 + PASSPORT_LANES):
        q += s.l_len[lane]
    out[8] = q
    q = 0.0
    for lane in range(LANE_SECURITY0, LANE_SECURITY0 + SECURITY_LANES):
        q += s.l_len[lane]
    out[9] = q

// Connection Scan Algorithm (Pareto profile), C++ port of journey/Router.java.
//
// Java engine: each station keeps one packed 64-bit tuple per journey, and every connection
// walks the whole front of its arrival station.
// Here: each station keeps, per departure time, the best arrival for 0..15 changes, already
// cumulated over later departures. One lookup replaces the walk, and dominance is a fixed
// 16-lane comparison that the compiler vectorizes.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace csa {

constexpr int K = 16;               // lanes: 0..15 changes
constexpr uint16_t INF = 0xFFFF;

struct Connection { uint16_t depStation, arrStation, dep, arr; uint32_t trip; };
struct Transfer { uint16_t from; uint8_t minutes; };

// One day of timetable. Connections are sorted by decreasing departure time.
struct Timetable {
    int stations = 0, trips = 0;
    std::vector<Connection> connections;
    std::vector<uint8_t> tripPos;          // position of each connection in its trip
    std::vector<uint32_t> transferStart;   // transfers arriving at s: [start[s], start[s + 1])
    std::vector<Transfer> transfers;
};

struct Journey {
    int dep, arr, changes;
    uint32_t connection;                   // first connection to take
    int skipped;                           // stops to stay on board after it
    bool operator==(const Journey&) const = default;
};

class Search {
    struct Labels { alignas(16) uint16_t a[K]; };
    struct Payloads { uint32_t p[K]; };
    struct Front {                         // sorted by decreasing departure time
        std::vector<int16_t> dep;
        std::vector<Labels> labels;
        std::vector<Payloads> payloads;
        void clear() { dep.clear(); labels.clear(); payloads.clear(); }
        // Last entry leaving at or after t, or -1.
        int find(int t) const {
            int i = (int) dep.size() - 1;
            while (i >= 0 && dep[i] < t) i--;
            return i;
        }
    };

    const Timetable& tt;
    std::vector<Front> fronts;
    std::vector<Labels> tripLabels;
    std::vector<Payloads> tripPayloads;    // position in the trip where to get off
    std::vector<int> walk;                 // minutes on foot to the destination, or -1

    static Labels unreachable() { Labels l; std::memset(&l, 0xFF, sizeof l); return l; }

    static bool improves(const Labels& x, const Labels& y) {
        uint16_t any = 0;
        for (int c = 0; c < K; c++) any |= x.a[c] < y.a[c] ? 0xFFFF : 0;
        return any;
    }

    // The next connections touch unrelated stations and trips: load their labels ahead of time.
    void prefetch(size_t i) const {
        if (i + 24 >= tt.connections.size()) return;
        const Connection& far = tt.connections[i + 24];
        __builtin_prefetch(&tripLabels[far.trip], 1);
        __builtin_prefetch(&fronts[far.arrStation]);
        __builtin_prefetch(&fronts[far.depStation]);
        const Connection& near = tt.connections[i + 10];
        for (int s : {near.arrStation, near.depStation}) {
            const Front& f = fronts[s];
            if (f.dep.empty()) continue;
            __builtin_prefetch(&f.dep.back());
            __builtin_prefetch(&f.labels.back());
        }
    }

    static void insert(Front& f, int at, int dep, const Labels& t, const Payloads& p) {
        if (at < 0 || f.dep[at] != dep) {  // new departure time: start from the later ones
            Labels l = at < 0 ? unreachable() : f.labels[at];
            Payloads q = at < 0 ? Payloads{} : f.payloads[at];
            at++;
            f.dep.insert(f.dep.begin() + at, (int16_t) dep);
            f.labels.insert(f.labels.begin() + at, l);
            f.payloads.insert(f.payloads.begin() + at, q);
        }
        for (size_t y = at; y < f.dep.size(); y++) {
            Labels& l = f.labels[y];
            Payloads& q = f.payloads[y];
            for (int c = 0; c < K; c++) {
                q.p[c] = t.a[c] < l.a[c] ? p.p[c] : q.p[c];
                l.a[c] = std::min(l.a[c], t.a[c]);
            }
        }
    }

public:
    explicit Search(const Timetable& timetable)
        : tt(timetable), fronts(tt.stations), tripLabels(tt.trips), tripPayloads(tt.trips),
          walk(tt.stations) {}

    // Computes the journeys from every station to destination.
    void run(int destination) {
        for (Front& f : fronts) f.clear();
        std::fill(tripLabels.begin(), tripLabels.end(), unreachable());
        std::fill(walk.begin(), walk.end(), -1);
        for (uint32_t i = tt.transferStart[destination]; i < tt.transferStart[destination + 1]; i++) {
            auto [s, m] = tt.transfers[i];
            walk[s] = walk[s] < 0 ? m : std::min<int>(walk[s], m);
        }

        for (size_t i = 0; i < tt.connections.size(); i++) {
            prefetch(i);
            const Connection& k = tt.connections[i];
            Labels& t = tripLabels[k.trip];
            const Front& arrival = fronts[k.arrStation];
            if (t.a[K - 1] == INF && arrival.dep.empty() && walk[k.arrStation] < 0) continue;

            // Get off here: change (one more lane), or walk to the destination.
            Labels g = unreachable();
            if (int j = arrival.find(k.arr); j >= 0)
                std::memcpy(g.a + 1, arrival.labels[j].a, sizeof(uint16_t) * (K - 1));
            if (walk[k.arrStation] >= 0) {
                uint16_t w = k.arr + walk[k.arrStation];
                for (int c = 0; c < K; c++) g.a[c] = std::min(g.a[c], w);
            }

            // Or stay on board: keep the best of both.
            if (improves(g, t)) {
                Payloads& off = tripPayloads[k.trip];
                for (int c = 0; c < K; c++) {
                    off.p[c] = g.a[c] < t.a[c] ? tt.tripPos[i] : off.p[c];
                    t.a[c] = std::min(t.a[c], g.a[c]);
                }
            }
            if (t.a[K - 1] == INF) continue;

            const Front& departure = fronts[k.depStation];
            if (int q = departure.find(k.dep); q >= 0 && !improves(t, departure.labels[q])) continue;

            Payloads p;
            bool ready = false;
            for (uint32_t e = tt.transferStart[k.depStation]; e < tt.transferStart[k.depStation + 1]; e++) {
                auto [s, m] = tt.transfers[e];
                int dep = (int) k.dep - m;
                Front& f = fronts[s];
                int at = f.find(dep);
                if (at >= 0 && !improves(t, f.labels[at])) continue;
                if (!ready) {
                    ready = true;
                    const Payloads& off = tripPayloads[k.trip];
                    uint32_t hi = (uint32_t) i << 8, pos = tt.tripPos[i];
                    for (int c = 0; c < K; c++) p.p[c] = hi | ((off.p[c] - pos) & 255);
                }
                insert(f, at, dep, t, p);
            }
        }
    }

    // Calls action on every Pareto-optimal journey of a station, latest departure first.
    template <class Action> void forEach(int station, Action action) const {
        const Front& f = fronts[station];
        for (size_t e = 0; e < f.dep.size(); e++)
            for (int c = 0; c < K; c++) {
                uint16_t v = f.labels[e].a[c];
                if (v == INF || (c && f.labels[e].a[c - 1] <= v) || (e && f.labels[e - 1].a[c] <= v)) continue;
                uint32_t p = f.payloads[e].p[c];
                action(Journey{f.dep[e], v, c, p >> 8, (int) (p & 255)});
            }
    }

    std::vector<Journey> journeys(int station) const {
        std::vector<Journey> r;
        forEach(station, [&](const Journey& j) { r.push_back(j); });
        return r;
    }
};

// Runs one search per destination on several threads. The timetable is shared and never written;
// each thread owns its Search, so the only shared mutable state is the index of the next query.
// Calls done(i, search) on the thread that computed destinations[i]: calls may overlap.
template <class Done>
void runAll(const Timetable& timetable, const std::vector<int>& destinations, int threads, Done done) {
    std::atomic<size_t> next{0};
    auto work = [&] {
        Search search(timetable);
        for (size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < destinations.size();) {
            search.run(destinations[i]);
            done(i, search);
        }
    };
    std::vector<std::thread> others;
    for (int t = 1; t < threads; t++) others.emplace_back(work);
    work();
    for (std::thread& t : others) t.join();
}

}  // namespace csa

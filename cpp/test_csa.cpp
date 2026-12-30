// Tests of csa.hpp on small timetables: cases worked out by hand, then random timetables
// compared with a slow and independent solver.
#include "csa.hpp"
#include <array>
#include <cstdio>
#include <random>
#include <string>
using namespace std;
using csa::Journey;

struct Stop { int station, arr, dep; };         // arr is ignored at the first stop, dep at the last
struct Walk { int from, to, minutes; };

csa::Timetable build(int stations, const vector<vector<Stop>>& trips, const vector<Walk>& walks) {
    struct Row { csa::Connection c; uint8_t pos; };
    vector<Row> rows;
    for (size_t t = 0; t < trips.size(); t++)
        for (size_t i = 0; i + 1 < trips[t].size(); i++) {
            const Stop &a = trips[t][i], &b = trips[t][i + 1];
            rows.push_back({{(uint16_t) a.station, (uint16_t) b.station, (uint16_t) a.dep, (uint16_t) b.arr, (uint32_t) t}, (uint8_t) i});
        }
    stable_sort(rows.begin(), rows.end(), [](const Row& x, const Row& y) { return x.c.dep > y.c.dep; });
    csa::Timetable tt;
    tt.stations = stations;
    tt.trips = trips.size();
    for (const Row& r : rows) { tt.connections.push_back(r.c); tt.tripPos.push_back(r.pos); }
    for (int s = 0; s < stations; s++) {
        tt.transferStart.push_back(tt.transfers.size());
        for (const Walk& w : walks) if (w.to == s) tt.transfers.push_back({(uint16_t) w.from, (uint8_t) w.minutes});
    }
    tt.transferStart.push_back(tt.transfers.size());
    return tt;
}

int failures = 0, checks = 0;

string text(const vector<Journey>& js) {
    string r;
    for (const Journey& j : js)
        r += " (dep " + to_string(j.dep) + " arr " + to_string(j.arr) + " changes " + to_string(j.changes)
           + " connection " + to_string(j.connection) + " skipped " + to_string(j.skipped) + ")";
    return r.empty() ? " none" : r;
}

void expect(const string& name, const vector<Journey>& got, const vector<Journey>& want) {
    checks++;
    if (got == want) return;
    failures++;
    printf("FAIL %s\n  got: %s\n  want:%s\n", name.c_str(), text(got).c_str(), text(want).c_str());
}

// Stations A = 0, B = 1, C = 2, and 2 minutes to change (or to leave the station) everywhere.
const vector<Walk> TWO_MINUTES = {{0, 0, 2}, {1, 1, 2}, {2, 2, 2}};

void handWorked() {
    // Slow direct train A 8:00 -> B 8:20/8:25 -> C 9:00, or A 8:10 -> B 8:25 then B 8:30 -> C 8:50.
    // Scan order: 0 = B 8:30, 1 = B 8:25, 2 = A 8:10, 3 = A 8:00.
    vector<vector<Stop>> trips = {{{0, 0, 480}, {1, 500, 505}, {2, 540, 0}}, {{0, 0, 490}, {1, 505, 0}}, {{1, 0, 510}, {2, 530, 0}}};
    csa::Timetable t = build(3, trips, TWO_MINUTES);
    csa::Search s(t);
    s.run(2);
    expect("faster with a change, or direct", s.journeys(0), {{488, 532, 1, 2, 0}, {478, 542, 0, 3, 1}});
    expect("a later and faster train dominates", s.journeys(1), {{508, 532, 0, 0, 0}});
    expect("no train from the destination", s.journeys(2), {});

    s.run(0);
    expect("no train towards A", s.journeys(2), {});
    s.run(2);
    expect("a search leaves nothing behind for the next one", s.journeys(0), {{488, 532, 1, 2, 0}, {478, 542, 0, 3, 1}});

    // The second train now leaves B at 8:26: too short after 8:25, still fine after 8:20.
    trips[2] = {{1, 0, 506}, {2, 526, 0}};
    t = build(3, trips, TWO_MINUTES);
    csa::Search tight(t);
    tight.run(2);
    expect("a one-minute change is missed", tight.journeys(0), {{478, 542, 0, 3, 1}, {478, 528, 1, 3, 0}});

    // Exactly two minutes is enough.
    trips[2] = {{1, 0, 507}, {2, 527, 0}};
    t = build(3, trips, TWO_MINUTES);
    csa::Search exact(t);
    exact.run(2);
    expect("a two-minute change is caught", exact.journeys(0), {{488, 527 + 2, 1, 2, 0}, {478, 542, 0, 3, 1}});

    // Boarding at the second stop of a train and staying on for one more: "skipped" counts from there.
    t = build(4, {{{0, 0, 490}, {1, 498, 500}, {2, 508, 510}, {3, 520, 0}}}, {{0, 0, 2}, {1, 1, 2}, {2, 2, 2}, {3, 3, 2}});
    csa::Search midway(t);
    midway.run(3);
    expect("boarding midway", midway.journeys(1), {{498, 522, 0, 1, 1}});

    // A bus just after midnight, reached on foot: the departure from home is negative.
    t = build(3, {{{1, 0, 3}, {2, 20, 0}}}, {{0, 0, 2}, {1, 1, 2}, {2, 2, 2}, {0, 1, 10}});
    csa::Search night(t);
    night.run(2);
    expect("walk to the first stop, leaving before midnight", night.journeys(0), {{-7, 22, 0, 0, 0}});
}

// Slow solver: earliest arrival when boarding connection i with exactly c changes, straight from
// the definition of a journey, then a pairwise Pareto filter.
vector<array<int, 3>> slow(const csa::Timetable& t, int from, int to) {
    constexpr int NONE = 1 << 20;
    const auto& cs = t.connections;
    int n = cs.size();
    auto walk = [&](int a, int b) {
        int best = NONE;
        for (uint32_t i = t.transferStart[b]; i < t.transferStart[b + 1]; i++)
            if (t.transfers[i].from == a) best = min<int>(best, t.transfers[i].minutes);
        return best;
    };
    vector<vector<int>> best(csa::K, vector<int>(n, NONE));
    for (int c = 0; c < csa::K; c++)
        for (int i = 0; i < n; i++)
            for (int j = 0; j < n; j++) {
                if (cs[j].trip != cs[i].trip || t.tripPos[j] < t.tripPos[i]) continue;
                if (c == 0) best[c][i] = min(best[c][i], cs[j].arr + walk(cs[j].arrStation, to));
                else for (int b = 0; b < n; b++)
                    if (cs[j].arr + walk(cs[j].arrStation, cs[b].depStation) <= cs[b].dep) best[c][i] = min(best[c][i], best[c - 1][b]);
            }
    vector<array<int, 3>> all, front;
    for (int c = 0; c < csa::K; c++)
        for (int i = 0; i < n; i++) {
            int w = walk(from, cs[i].depStation);
            if (w < NONE && best[c][i] < NONE) all.push_back({cs[i].dep - w, best[c][i], c});
        }
    sort(all.begin(), all.end());
    all.erase(unique(all.begin(), all.end()), all.end());
    for (auto& x : all) {
        bool dominated = false;
        for (auto& y : all) dominated |= y != x && y[0] >= x[0] && y[1] <= x[1] && y[2] <= x[2];
        if (!dominated) front.push_back(x);
    }
    return front;
}

int randomTimetables(int rounds) {
    mt19937 g(2027);
    auto pick = [&](int a, int b) { return (int) (a + g() % (b - a + 1)); };
    int found = 0;
    for (int r = 0; r < rounds; r++) {
        int stations = pick(3, 7);
        vector<vector<Stop>> trips(pick(3, 10));
        for (auto& trip : trips) {
            int time = pick(0, 90);
            for (int i = 0, n = pick(2, 5); i < n; i++) {
                int station = pick(0, stations - 1);
                if (i && station == trip.back().station) station = (station + 1) % stations;
                int arr = time, dep = arr + pick(0, 3);
                trip.push_back({station, arr, dep});
                time = dep + pick(1, 15);
            }
        }
        // A few footpaths, closed so that walking via a third station is never shorter.
        vector<vector<int>> d(stations, vector<int>(stations, 1000));
        for (int a = 0; a < stations; a++) d[a][a] = pick(0, 4);
        for (int k = pick(0, 3); k > 0; k--) { int a = pick(0, stations - 1), b = pick(0, stations - 1); if (a != b) d[a][b] = d[b][a] = pick(3, 12); }
        for (int k = 0; k < stations; k++) for (int a = 0; a < stations; a++) for (int b = 0; b < stations; b++)
            if (a != b && a != k && b != k) d[a][b] = min(d[a][b], d[a][k] + d[k][b]);
        vector<Walk> walks;
        for (int a = 0; a < stations; a++) for (int b = 0; b < stations; b++) if (d[a][b] < 200) walks.push_back({a, b, d[a][b]});

        csa::Timetable t = build(stations, trips, walks);
        csa::Search s(t);
        for (int to = 0; to < stations; to++) {
            s.run(to);
            for (int from = 0; from < stations; from++) {
                vector<array<int, 3>> got, want = slow(t, from, to);
                for (const Journey& j : s.journeys(from)) got.push_back({j.dep, j.arr, j.changes});
                sort(got.begin(), got.end());
                checks++;
                found += want.size();
                if (got != want) { failures++; printf("FAIL random timetable %d, %d -> %d: %zu journeys, expected %zu\n", r, from, to, got.size(), want.size()); }
            }
        }
    }
    return found;
}

// The same queries on 1 and 4 threads: every destination done once, with the same journeys.
void parallel() {
    mt19937 g(7);
    auto pick = [&](int a, int b) { return (int) (a + g() % (b - a + 1)); };
    constexpr int STATIONS = 40;
    vector<vector<Stop>> trips(200);
    for (auto& trip : trips) {
        int time = pick(0, 600), station = pick(0, STATIONS - 1);
        for (int i = 0; i < 8; i++) {
            trip.push_back({station, time, time + 1});
            time += pick(3, 15);
            station = (station + pick(1, STATIONS - 1)) % STATIONS;
        }
    }
    vector<Walk> walks;
    for (int s = 0; s < STATIONS; s++) walks.push_back({s, s, 2});
    csa::Timetable t = build(STATIONS, trips, walks);

    vector<int> destinations;
    for (int i = 0; i < 400; i++) destinations.push_back(i % STATIONS);
    auto all = [&](int threads) {
        vector<vector<Journey>> r(destinations.size());
        csa::runAll(t, destinations, threads, [&](size_t i, const csa::Search& s) {
            for (int from = 0; from < STATIONS; from++) s.forEach(from, [&](const Journey& j) { r[i].push_back(j); });
        });
        return r;
    };
    auto one = all(1), four = all(4);
    for (size_t i = 0; i < one.size(); i++) expect("query " + to_string(i) + " on 4 threads", four[i], one[i]);
    checks++;
    if (one[0].empty()) { failures++; printf("FAIL the parallel test found no journey\n"); }
}

int main() {
    handWorked();
    int hand = checks, journeys = randomTimetables(300);
    int fronts = checks - hand;
    parallel();
    printf("%d hand-worked checks, %d random fronts (%d journeys), %d parallel checks, %d failures\n",
           hand, fronts, journeys, checks - hand - fronts, failures);
    return failures ? 1 : 0;
}

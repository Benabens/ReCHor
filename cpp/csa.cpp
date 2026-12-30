// Reads the binary timetables, checks csa.hpp against the Java engine and times both.
//
// Usage: csa <timetable dir> <date> <reference file written by Reference.java>
#include "csa.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
using namespace std;

struct File { const uint8_t* p; size_t n; };

File mapFile(const string& name) {
    int fd = open(name.c_str(), O_RDONLY);
    if (fd < 0) { perror(name.c_str()); exit(1); }
    struct stat s;
    fstat(fd, &s);
    void* p = mmap(nullptr, s.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) { perror(name.c_str()); exit(1); }
    return {(const uint8_t*) p, (size_t) s.st_size};
}

uint16_t u16(const uint8_t* p) { return p[0] << 8 | p[1]; }
uint32_t u32(const uint8_t* p) { return (uint32_t) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

csa::Timetable load(const string& dir, const string& date) {
    File con = mapFile(dir + "/" + date + "/connections.bin"), trips = mapFile(dir + "/" + date + "/trips.bin");
    File sta = mapFile(dir + "/stations.bin"), pla = mapFile(dir + "/platforms.bin"), tra = mapFile(dir + "/transfers.bin");
    csa::Timetable t;
    t.stations = sta.n / 10;
    t.trips = trips.n / 4;

    vector<uint16_t> stationOf;                 // stop id (station or platform) -> station id
    for (int i = 0; i < t.stations; i++) stationOf.push_back(i);
    for (size_t i = 0; i < pla.n / 4; i++) stationOf.push_back(u16(pla.p + 4 * i + 2));

    for (size_t i = 0; i < con.n / 12; i++) {
        const uint8_t* p = con.p + 12 * i;
        uint32_t tripAndPos = u32(p + 8);
        t.connections.push_back({stationOf[u16(p)], stationOf[u16(p + 4)], u16(p + 2), u16(p + 6), tripAndPos >> 8});
        t.tripPos.push_back(tripAndPos & 255);
    }

    size_t n = tra.n / 5;                       // group the transfers by arrival station
    t.transferStart.assign(t.stations + 1, 0);
    t.transfers.resize(n);
    for (size_t i = 0; i < n; i++) t.transferStart[u16(tra.p + 5 * i + 2) + 1]++;
    for (int i = 0; i < t.stations; i++) t.transferStart[i + 1] += t.transferStart[i];
    vector<uint32_t> next = t.transferStart;
    for (size_t i = 0; i < n; i++) {
        const uint8_t* p = tra.p + 5 * i;
        t.transfers[next[u16(p + 2)]++] = {u16(p), p[4]};
    }
    return t;
}

uint64_t mix(uint64_t x) {
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27; x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

void stats(const char* name, vector<double> v) {
    sort(v.begin(), v.end());
    printf("%s median %.1f p95 %.1f max %.1f ms\n", name, v[v.size() / 2], v[v.size() * 95 / 100], v.back());
}

int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: csa <timetable> <date> <reference>\n"); return 1; }
    csa::Timetable t = load(argv[1], argv[2]);
    csa::Search search(t);

    struct Query { int destination; uint64_t count, hash; double ms; };
    vector<Query> queries;
    ifstream in(argv[3]);
    for (Query q; in >> q.destination >> q.count >> q.hash >> q.ms;) queries.push_back(q);
    if (queries.size() != 110) { fprintf(stderr, "expected 110 reference queries, got %zu\n", queries.size()); return 1; }

    auto matches = [&](const Query& q, const csa::Search& result) {
        uint64_t count = 0, hash = 0;
        for (int s = 0; s < t.stations; s++)
            result.forEach(s, [&](const csa::Journey& j) {
                count++;
                hash += mix((uint64_t) s << 40 | (uint64_t) (j.dep + 240) << 20 | (uint64_t) (j.arr + 240) << 7 | j.changes);
            });
        return count == q.count && hash == q.hash;
    };
    auto now = [] { return chrono::steady_clock::now(); };
    using Millis = chrono::duration<double, milli>;

    for (int i = 0; i < 3; i++) search.run(queries[i].destination);   // warm-up
    size_t identical = 0;
    vector<double> java[2], cpp[2];                                   // 10 large stations, 100 random
    for (size_t i = 0; i < queries.size(); i++) {
        auto start = now();
        search.run(queries[i].destination);
        cpp[i >= 10].push_back(Millis(now() - start).count());
        java[i >= 10].push_back(queries[i].ms);
        if (matches(queries[i], search)) identical++;
        else printf("DIFF destination %d\n", queries[i].destination);
    }
    printf("identical %zu/%zu\n", identical, queries.size());
    stats("java large ", java[0]); stats("c++  large ", cpp[0]);
    stats("java random", java[1]); stats("c++  random", cpp[1]);
    bool ok = identical == queries.size();

    // Throughput: the 110 queries on several threads. Checked once, then timed 5 times.
    vector<int> destinations;
    for (const Query& q : queries) destinations.push_back(q.destination);
    double single = 0;
    for (int threads : {1, 2, 4, 8}) {
        atomic<size_t> same{0};
        csa::runAll(t, destinations, threads, [&](size_t i, const csa::Search& s) { same += matches(queries[i], s); });
        vector<double> perSecond;
        for (int round = 0; round < 5; round++) {
            auto start = now();
            csa::runAll(t, destinations, threads, [](size_t, const csa::Search&) {});
            perSecond.push_back(queries.size() * 1000 / Millis(now() - start).count());
        }
        sort(perSecond.begin(), perSecond.end());
        double median = perSecond[2];
        if (threads == 1) single = median;
        printf("%d thread%s identical %zu/%zu, %.1f queries/s (%.1f to %.1f), x%.1f\n", threads, threads > 1 ? "s," : ", ",
               same.load(), queries.size(), median, perSecond.front(), perSecond.back(), median / single);
        ok &= same == queries.size();
    }
    return ok ? 0 : 1;
}

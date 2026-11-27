# jemz-modules

The C++20 modules I wrote for **Jemz** (formerly SGGotWhat?), a team app for finding events and lesser-known places around Singapore. The full app is a six-person project at SIT-DigiPen and its repository is private, so this repo holds only code where every line is mine, plus the tests I wrote for it.

It builds on its own and has no app, graphics or network code. You give it plain data and it gives back plain results.

## What's in here

| Module | What it does |
| --- | --- |
| `persona_clustering` | Turns each user's taps, saves and "going" into a preference vector over categories, then groups users with seeded k-means (k-means++ start). |
| `collaborative` | For each user, scores spots by how much *other* people in their cluster engaged with them, leaving the user's own activity out. This feeds the ranker as a "people like you liked this" factor. |
| `cluster_exploration` | Finds a cluster's nearest neighbours and builds a profile of what each neighbour likes *more* than the user's own cluster does, so a feed can include picks slightly outside the user's usual taste. |
| `recompute` | Rebuilds the clusters, the collaborative scores and recent trending a slice at a time, so the work can be spread over frames without stalling the app. |
| `offline_metric` | Precision@k, and matching a user to the nearest persona profile, for measuring the ranker offline. |
| `visit_order` | The quickest order to visit a list of stops, given a table of travel minutes. |
| `travel_times` | Stores travel minutes between places (from a routing service) so `visit_order` can use them. |
| `GeoPoint`, `GeoPolygon` | Haversine distance, point-in-polygon with holes, and distance to a polygon's edge. |
| `LandBoundary` | Loads Singapore's land outline and checks whether a point is on land in Singapore, allowing a margin off the coast. |

## Three things worth reading

### Same seed, same clusters, on every machine

**Problem:** the clustering gave different results on Windows and Linux with the same seed. That broke any test or comparison between runs.

**Cause:** `std::uniform_real_distribution` and the other standard distributions are allowed to differ between standard library implementations. MSVC and libstdc++ really do produce different numbers from the same engine.

**Fix:** k-means uses its own SplitMix64 generator and does its own scaling to a range, so a seed means the same thing everywhere. Ties are broken by fixed rules, not by container order, and `model_hash` fingerprints a result so two runs can be compared in one line. The tests check that the same seed gives the same clusters.

### Exact up to 12 stops, then a good guess

`best_visit_order` finds the order with the least total travel time.

- **Up to 12 stops:** Held-Karp dynamic programming, which is exact. It considers every order through subsets of stops, at O(n² · 2ⁿ) time. On my desktop a 12-stop route takes about 2.7 ms (Release build).
- **More than 12 stops:** the exact method grows too fast. The solver starts from nearest-first and improves it with 2-opt, reversing a stretch of the route whenever that makes it shorter. It isn't guaranteed optimal, but it's never worse than nearest-first, and a test checks that.

The table can be one-way (A to B can take a different time from B to A), and it can have missing legs. Those are treated as a very long trip, used only when nothing else works. A test compares the solver against brute force on 600 random routes of up to 8 stops, including one-way and missing-leg cases.

### Recomputing without freezing the app

The app runs on phones, and clustering 10,000 users is too much work to fit in one frame. `Recompute` splits the work into units (one interaction or one spot), and `step(Budget)` does at most `Budget` units. `step_for` runs chunks until a time slice (for example 2 ms) is used up.

The search keeps using the old model until the new one is completely finished, so results never come from a half-built model. However the work is sliced, the finished model is the same as computing it all in one go.

## Build and test

You need CMake 3.24+ and a C++20 compiler. CMake downloads [nlohmann/json](https://github.com/nlohmann/json) itself.

```
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

There are 39 tests, and each runs one case by name, for example `VisitOrderTesting matches_brute_force`. The code builds without warnings with MSVC at `/W4`.

## What isn't here

- **The ranker and nearby search.** Teammates also worked on those files, so I left them out. `types.h` holds the plain data types these modules share with the ranker, which are my own lines from that header.
- **Tests that need the full app.** Some of my tests need the ranker, or the app's place and event data, which isn't mine to publish. I removed those tests here; 39 of them remain.
- **Results measured in the full app.** These include precision@10 going up 11% over the previous ranker on 10,000 synthetic users. Those tests need the app's data, so they aren't in this repo.

## Data

`data/singapore_boundary.json` contains information from Master Plan 2025 Region Boundary (No Sea), accessed in October 2026 from data.gov.sg, which is made available under the terms of the [Singapore Open Data Licence version 1.0](https://data.gov.sg/open-data-licence). I merged the regions and simplified the outline to about 25 m. This use does not imply endorsement by the Singapore Government.

---

Lim Liang Zhou · [LinkedIn](https://www.linkedin.com/in/lim-liang-zhou/) · l.liangzhou@digipen.edu

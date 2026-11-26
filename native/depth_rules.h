#pragma once
#include <cstddef>
#include <cstdint>

namespace labyrinth {
// Neue lokale, virtuelle Abfrageflags; docs/flag-register.md.
inline constexpr uint32_t depthQueryFirst = 9146201;
inline constexpr uint32_t depthQueryCount = 5;
inline constexpr uint32_t ratingBaseFlag = 1159022;
inline constexpr uint32_t ratingFlagCount = 14;
inline constexpr uint32_t ratingMarkerFlag = ratingBaseFlag + ratingFlagCount;
inline constexpr uint32_t ratingMarkerBits = 5;
inline constexpr uint32_t ratingMarkerValue = 18;
inline constexpr uint32_t testRatingPending = 9146210;
inline constexpr uint32_t testRatingBits = 9146211;
inline constexpr uint32_t testRatingApplied = 9146225;
inline constexpr uint32_t resultBeforeQuery = 9146230;
inline constexpr uint32_t resultAfterQuery = 9146231;
// Podest-Text per DLL (12.11.2026): an, sobald alle drei Platzhalter im Speicher gefunden sind.
inline constexpr uint32_t gateTextReady = 9146240;
struct Rank { uint32_t depth; uint32_t upper; };
// Eigene Offline-Testgrenzen, keine aus dem Spiel exportierte Tabelle.
inline constexpr Rank offlineRanks[] = {
    {1, 999}, {2, 1999}, {3, 3999}, {4, 5999}, {5, 9999}
};
inline bool validRanks(const Rank* ranks, size_t count) {
    if (!ranks || count < 1 || count > 32) return false;
    for (size_t i = 0; i < count; ++i) {
        if (ranks[i].depth != i + 1 || ranks[i].upper > 0xffffff ||
            (i && ranks[i].upper <= ranks[i - 1].upper)) return false;
    }
    return true;
}
inline uint32_t ratingForDepth(const Rank* ranks, uint32_t depth) {
    return depth == 1 ? 0 : ranks[depth - 2].upper + 1;
}
inline uint32_t depthForRating(const Rank* ranks, size_t count, uint32_t rating) {
    for (size_t i = 0; i < count; ++i)
        if (rating <= ranks[i].upper) return ranks[i].depth;
    return ranks[count - 1].depth;
}
inline uint32_t upperForDepth(const Rank* ranks, size_t count, uint32_t depth) {
    for (size_t i = 0; i < count; ++i)
        if (ranks[i].depth == depth) return ranks[i].upper;
    return 0;
}
}

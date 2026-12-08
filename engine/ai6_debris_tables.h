#ifndef AI6_DEBRIS_TABLES_H
#define AI6_DEBRIS_TABLES_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

/* Binary-verified static tables extracted verbatim from ningen_debris AI6WIN.exe */
#define AI6_DEBRIS_CG_GROUP_COUNT     153
#define AI6_DEBRIS_CG_MAX_VARS        19
#define AI6_DEBRIS_SCENE_COUNT        104
#define AI6_DEBRIS_BGM_COUNT          12
#define AI6_DEBRIS_MOVIE_COUNT        42
#define AI6_DEBRIS_MOV_TRIGGER_COUNT  129

#if defined(__GNUC__) || defined(__clang__)
#define AI6_DEBRIS_MAYBE_UNUSED __attribute__((unused))
#else
#define AI6_DEBRIS_MAYBE_UNUSED
#endif

typedef struct {
    uint16_t    main_flag;
    uint8_t     var_count;
    const char *var_thumb;
    const char *stems[AI6_DEBRIS_CG_MAX_VARS];
    uint16_t    flags[AI6_DEBRIS_CG_MAX_VARS];
} Ai6DebrisCgGroup;

typedef struct {
    uint16_t    flag;
    uint8_t     frames;
    const char *thumb;
} Ai6DebrisScene;

typedef struct {
    const char *name;
    uint8_t     idx;
} Ai6DebrisMovTrigger;

static const Ai6DebrisCgGroup AI6_DEBRIS_MAYBE_UNUSED k_debris_cg_groups[AI6_DEBRIS_CG_GROUP_COUNT] = {
    /*   0 */ { 2000,  2, "cg_ev01.akb", { "ev01", "ev01a" }, { 2000, 2001 } },
    /*   1 */ { 2002,  1, "cg_ev02.akb", { "ev02" }, { 2002 } },
    /*   2 */ { 2003,  1, "cg_ev03.akb", { "ev03" }, { 2003 } },
    /*   3 */ { 2004,  5, "cg_ev04.akb", { "ev04", "ev04a", "ev04b", "ev04bb", "ev04ba" }, { 2004, 2005, 2006, 2007, 2008 } },
    /*   4 */ { 2009,  4, "cg_ev05.akb", { "ev05", "ev05b", "ev05c", "ev05d" }, { 2009, 2010, 2011, 2012 } },
    /*   5 */ { 2013,  1, "cg_ev06.akb", { "ev06" }, { 2013 } },
    /*   6 */ { 2014,  1, "cg_ev07.akb", { "ev07" }, { 2014 } },
    /*   7 */ { 2015,  3, "cg_ev11a.akb", { "ev11a", "ev11b", "ev11" }, { 2015, 2016, 2017 } },
    /*   8 */ { 2018,  5, "cg_ev08.akb", { "ev08", "ev08a", "ev08b", "ev08c", "ev08d" }, { 2018, 2019, 2020, 2021, 2022 } },
    /*   9 */ { 2023,  2, "cg_ev05a.akb", { "ev05a", "ev05e" }, { 2023, 2024 } },
    /*  10 */ { 2025,  1, "cg_ev12.akb", { "ev12" }, { 2025 } },
    /*  11 */ { 2026,  1, "cg_ev13.akb", { "ev13" }, { 2026 } },
    /*  12 */ { 2027,  6, "cg_ev14.akb", { "ev14", "ev14a", "ev14b", "ev14c", "ev14d", "ev14e" }, { 2027, 2028, 2029, 2030, 2031, 2032 } },
    /*  13 */ { 2033,  1, "cg_ev15.akb", { "ev15" }, { 2033 } },
    /*  14 */ { 2034,  1, "cg_ev16.akb", { "ev16" }, { 2034 } },
    /*  15 */ { 2035,  1, "cg_ev17.akb", { "ev17" }, { 2035 } },
    /*  16 */ { 2036,  3, "cg_ev23.akb", { "ev23", "ev23a", "ev23b" }, { 2036, 2037, 2038 } },
    /*  17 */ { 2039,  3, "cg_ev24.akb", { "ev24", "ev24a", "ev24b" }, { 2039, 2040, 2041 } },
    /*  18 */ { 2042,  1, "cg_ev18.akb", { "ev18" }, { 2042 } },
    /*  19 */ { 2043,  1, "cg_ev19.akb", { "ev19" }, { 2043 } },
    /*  20 */ { 2044,  6, "cg_ev20.akb", { "ev20", "ev20aa", "ev20a", "ev20b", "ev20ba", "ev20c" }, { 2044, 2045, 2046, 2047, 2048, 2049 } },
    /*  21 */ { 2050,  4, "cg_ev21.akb", { "ev21", "ev21a", "ev21b", "ev21c" }, { 2050, 2051, 2052, 2053 } },
    /*  22 */ { 2054,  3, "cg_ev22.akb", { "ev22", "ev22a", "ev22b" }, { 2054, 2055, 2056 } },
    /*  23 */ { 2057,  1, "cg_ev25.akb", { "ev25" }, { 2057 } },
    /*  24 */ { 2058,  2, "cg_ev26.akb", { "ev26", "ev26a" }, { 2058, 2059 } },
    /*  25 */ { 2060,  1, "cg_ev62.akb", { "ev62" }, { 2060 } },
    /*  26 */ { 2061,  7, "cg_ev27.akb", { "ev27", "ev27a", "ev27d", "ev27b", "ev27c", "ev27e", "ev27f" }, { 2061, 2062, 2063, 2064, 2065, 2066, 2067 } },
    /*  27 */ { 2068,  3, "cg_ev28.akb", { "ev28", "ev28a", "ev28b" }, { 2068, 2069, 2070 } },
    /*  28 */ { 2071,  4, "cg_ev29.akb", { "ev29", "ev29a", "ev29b", "ev29c" }, { 2071, 2072, 2073, 2074 } },
    /*  29 */ { 2075,  3, "cg_ev30.akb", { "ev30", "ev30a", "ev30b" }, { 2075, 2076, 2077 } },
    /*  30 */ { 2078,  5, "cg_ev31.akb", { "ev31", "ev31a", "ev31b", "ev31aa", "ev31c" }, { 2078, 2079, 2080, 2081, 2082 } },
    /*  31 */ { 2083,  3, "cg_ev32.akb", { "ev32", "ev32a", "ev32b" }, { 2083, 2084, 2085 } },
    /*  32 */ { 2086,  1, "cg_ev33.akb", { "ev33" }, { 2086 } },
    /*  33 */ { 2087,  4, "cg_ev34.akb", { "ev34", "ev34a", "ev34b", "ev34c" }, { 2087, 2088, 2089, 2090 } },
    /*  34 */ { 2091,  5, "cg_ev35.akb", { "ev35", "ev35a", "ev35b", "ev35c", "ev35d" }, { 2091, 2092, 2093, 2094, 2095 } },
    /*  35 */ { 2096,  3, "cg_ev36.akb", { "ev36", "ev36a", "ev36b" }, { 2096, 2097, 2098 } },
    /*  36 */ { 2099, 12, "cg_ev37.akb", { "ev37", "ev37a", "ev37b", "ev37c", "ev37d", "ev37e", "ev37f", "ev37g", "ev37h", "ev37i", "ev37j", "ev37k" }, { 2099, 2100, 2101, 2102, 2103, 2104, 2105, 2106, 2107, 2108, 2109, 2110 } },
    /*  37 */ { 2111,  1, "cg_ev38.akb", { "ev38" }, { 2111 } },
    /*  38 */ { 2112,  6, "cg_ev39.akb", { "ev39", "ev39a", "ev39b", "ev39ba", "ev39c", "ev39d" }, { 2112, 2113, 2114, 2115, 2116, 2117 } },
    /*  39 */ { 2118,  3, "cg_ev40.akb", { "ev40", "ev40a", "ev40b" }, { 2118, 2119, 2120 } },
    /*  40 */ { 2121,  4, "cg_ev41.akb", { "ev41", "ev41a", "ev41b", "ev41c" }, { 2121, 2122, 2123, 2124 } },
    /*  41 */ { 2125,  3, "cg_ev42.akb", { "ev42", "ev42a", "ev42b" }, { 2125, 2126, 2127 } },
    /*  42 */ { 2128,  4, "cg_ev43.akb", { "ev43", "ev43a", "ev43b", "ev43c" }, { 2128, 2129, 2130, 2131 } },
    /*  43 */ { 2132,  2, "cg_ev44a.akb", { "ev44a", "ev44" }, { 2132, 2133 } },
    /*  44 */ { 2134,  2, "cg_ev37l.akb", { "ev37l", "ev37m" }, { 2134, 2135 } },
    /*  45 */ { 2136,  3, "cg_ev45.akb", { "ev45", "ev45a", "ev45b" }, { 2136, 2137, 2138 } },
    /*  46 */ { 2139,  1, "cg_ev46.akb", { "ev46" }, { 2139 } },
    /*  47 */ { 2140,  6, "cg_ev47e.akb", { "ev47e", "ev47a", "ev47", "ev47a2", "ev47c", "ev47d" }, { 2140, 2141, 2142, 2143, 2144, 2145 } },
    /*  48 */ { 2146,  1, "cg_ev48.akb", { "ev48" }, { 2146 } },
    /*  49 */ { 2147,  2, "cg_ev49.akb", { "ev49", "ev49a" }, { 2147, 2148 } },
    /*  50 */ { 2149,  4, "cg_ev50.akb", { "ev50", "ev50a", "ev50b", "ev50c" }, { 2149, 2150, 2151, 2152 } },
    /*  51 */ { 2153,  4, "cg_ev51z.akb", { "ev51z", "ev51", "ev51a", "ev51b" }, { 2153, 2154, 2155, 2156 } },
    /*  52 */ { 2157,  3, "cg_ev52.akb", { "ev52", "ev52a", "ev52b" }, { 2157, 2158, 2159 } },
    /*  53 */ { 2160,  2, "cg_ev53a.akb", { "ev53a", "ev53" }, { 2160, 2161 } },
    /*  54 */ { 2162,  4, "cg_ev54.akb", { "ev54", "ev54a", "ev54b", "ev54c" }, { 2162, 2163, 2164, 2165 } },
    /*  55 */ { 2166,  5, "cg_ev55.akb", { "ev55", "ev55a", "ev55b", "ev55c", "ev55d" }, { 2166, 2167, 2168, 2169, 2170 } },
    /*  56 */ { 2171,  6, "cg_ev56.akb", { "ev56", "ev56a", "ev56b", "ev56d", "ev56c", "ev56e" }, { 2171, 2172, 2173, 2174, 2175, 2176 } },
    /*  57 */ { 2177,  3, "cg_ev57.akb", { "ev57", "ev57a", "ev57b" }, { 2177, 2178, 2179 } },
    /*  58 */ { 2180,  6, "cg_ev58.akb", { "ev58", "ev58a", "ev58e", "ev58b", "ev58c", "ev58d" }, { 2180, 2181, 2182, 2183, 2184, 2185 } },
    /*  59 */ { 2186,  3, "cg_ev59.akb", { "ev59", "ev59a", "ev59b" }, { 2186, 2187, 2188 } },
    /*  60 */ { 2189,  3, "cg_ev61b.akb", { "ev61b", "ev61", "ev61a" }, { 2189, 2190, 2191 } },
    /*  61 */ { 2192,  3, "cg_ev60.akb", { "ev60", "ev60a", "ev60b" }, { 2192, 2193, 2194 } },
    /*  62 */ { 2195,  1, "cg_ev62a.akb", { "ev62a" }, { 2195 } },
    /*  63 */ { 2196,  1, "cg_ev63.akb", { "ev63" }, { 2196 } },
    /*  64 */ { 2197,  2, "cg_ev64.akb", { "ev64", "ev64a" }, { 2197, 2198 } },
    /*  65 */ { 2199,  2, "cg_ev65.akb", { "ev65", "ev65a" }, { 2199, 2200 } },
    /*  66 */ { 2201,  1, "cg_ev66.akb", { "ev66" }, { 2201 } },
    /*  67 */ { 2202,  5, "cg_ev67.akb", { "ev67", "ev67a", "ev67d", "ev67b", "ev67c" }, { 2202, 2203, 2204, 2205, 2206 } },
    /*  68 */ { 2207, 19, "cg_ev68.akb", { "ev68", "ev68a", "ev68ba", "ev68b", "ev68c", "ev68d", "ev68ca", "ev68e", "ev68f", "ev68l", "ev68h", "ev68i", "ev68g", "ev68j", "ev68k", "ev68o", "ev68q", "ev68ha", "ev68p" }, { 2207, 2208, 2209, 2210, 2211, 2212, 2213, 2214, 2215, 2216, 2217, 2218, 2219, 2220, 2221, 2222, 2223, 2224, 2225 } },
    /*  69 */ { 2226,  4, "cg_ev69.akb", { "ev69", "ev69a", "ev69b", "ev69bb" }, { 2226, 2227, 2228, 2229 } },
    /*  70 */ { 2230,  4, "cg_ev70.akb", { "ev70", "ev70a", "ev70b", "ev70c" }, { 2230, 2231, 2232, 2233 } },
    /*  71 */ { 2234,  9, "cg_ev71.akb", { "ev71", "ev71a", "ev71b", "ev71c", "ev71f", "ev71e", "ev71g", "ev71d", "ev71h" }, { 2234, 2235, 2236, 2237, 2238, 2239, 2240, 2241, 2242 } },
    /*  72 */ { 2243,  3, "cg_ev72.akb", { "ev72", "ev72a", "ev72b" }, { 2243, 2244, 2245 } },
    /*  73 */ { 2246,  2, "cg_ev73.akb", { "ev73", "ev73a" }, { 2246, 2247 } },
    /*  74 */ { 2248,  2, "cg_ev74.akb", { "ev74", "ev74a" }, { 2248, 2249 } },
    /*  75 */ { 2250,  3, "cg_ev75.akb", { "ev75", "ev75a", "ev75b" }, { 2250, 2251, 2252 } },
    /*  76 */ { 2253,  1, "cg_ev76.akb", { "ev76" }, { 2253 } },
    /*  77 */ { 2254,  8, "cg_ev77.akb", { "ev77", "ev77a", "ev77b", "ev77c", "ev77d", "ev77g", "ev77e", "ev77f" }, { 2254, 2255, 2256, 2257, 2258, 2508, 2259, 2260 } },
    /*  78 */ { 2261,  2, "cg_ev78.akb", { "ev78", "ev78a" }, { 2261, 2262 } },
    /*  79 */ { 2263,  8, "cg_ev79.akb", { "ev79", "ev79a", "ev79b", "ev79b2", "ev79c", "ev79d", "ev79e", "ev79aa" }, { 2263, 2264, 2265, 2509, 2266, 2267, 2268, 2269 } },
    /*  80 */ { 2270,  1, "cg_ev80.akb", { "ev80" }, { 2270 } },
    /*  81 */ { 2271,  3, "cg_ev81.akb", { "ev81", "ev81a", "ev81b" }, { 2271, 2272, 2273 } },
    /*  82 */ { 2274,  1, "cg_ev82.akb", { "ev82" }, { 2274 } },
    /*  83 */ { 2275,  3, "cg_ev83.akb", { "ev83", "ev83a", "ev83b" }, { 2275, 2276, 2277 } },
    /*  84 */ { 2278,  5, "cg_ev84.akb", { "ev84", "ev84a", "ev84b", "ev84c", "ev84d" }, { 2278, 2279, 2280, 2281, 2282 } },
    /*  85 */ { 2283,  1, "cg_ev85.akb", { "ev85" }, { 2283 } },
    /*  86 */ { 2284,  6, "cg_ev52c.akb", { "ev52c", "ev52d", "ev52e", "ev52f", "ev52o", "ev52g" }, { 2284, 2285, 2286, 2287, 2288, 2289 } },
    /*  87 */ { 2290,  5, "cg_ev53b.akb", { "ev53b", "ev53c", "ev53d", "ev53e", "ev53f" }, { 2290, 2291, 2292, 2293, 2294 } },
    /*  88 */ { 2295,  5, "cg_ev86.akb", { "ev86", "ev86a", "ev86b", "ev86c", "ev86d" }, { 2295, 2296, 2297, 2298, 2299 } },
    /*  89 */ { 2300, 10, "cg_ev87.akb", { "ev87", "ev87a", "ev87b", "ev87c", "ev87d", "ev87e", "ev87f", "ev87g", "ev87h", "ev87i" }, { 2300, 2301, 2302, 2303, 2304, 2305, 2306, 2307, 2308, 2309 } },
    /*  90 */ { 2310,  3, "cg_ev88.akb", { "ev88", "ev88a", "ev88b" }, { 2310, 2311, 2312 } },
    /*  91 */ { 2313,  3, "cg_ev89.akb", { "ev89", "ev89a", "ev89b" }, { 2313, 2314, 2315 } },
    /*  92 */ { 2316,  1, "cg_ev90.akb", { "ev90" }, { 2316 } },
    /*  93 */ { 2317,  1, "cg_ev91.akb", { "ev91" }, { 2317 } },
    /*  94 */ { 2318,  1, "cg_ev92.akb", { "ev92" }, { 2318 } },
    /*  95 */ { 2319,  2, "cg_ev93.akb", { "ev93", "ev93a" }, { 2319, 2320 } },
    /*  96 */ { 2321,  2, "cg_ev94a.akb", { "ev94a", "ev94" }, { 2321, 2322 } },
    /*  97 */ { 2323,  4, "cg_ev52h.akb", { "ev52h", "ev52i", "ev52j", "ev52k" }, { 2323, 2324, 2325, 2326 } },
    /*  98 */ { 2327,  1, "cg_ev06a.akb", { "ev06a" }, { 2327 } },
    /*  99 */ { 2328,  1, "cg_ev95.akb", { "ev95" }, { 2328 } },
    /* 100 */ { 2329,  3, "cg_ev96.akb", { "ev96", "ev96a", "ev96b" }, { 2329, 2330, 2331 } },
    /* 101 */ { 2332,  9, "cg_ev98.akb", { "ev98", "ev98a", "ev98b", "ev98c", "ev98i", "ev98d", "ev98e", "ev98f", "ev98g" }, { 2332, 2333, 2334, 2335, 2336, 2337, 2338, 2339, 2340 } },
    /* 102 */ { 2341,  1, "cg_ev99.akb", { "ev99" }, { 2341 } },
    /* 103 */ { 2342,  4, "cg_ev100a.akb", { "ev100a", "ev100", "ev100b", "ev100c" }, { 2342, 2343, 2344, 2345 } },
    /* 104 */ { 2346,  5, "cg_ev101.akb", { "ev101", "ev101a", "ev101b", "ev101c", "ev101d" }, { 2346, 2347, 2348, 2349, 2350 } },
    /* 105 */ { 2351,  1, "cg_ev102.akb", { "ev102" }, { 2351 } },
    /* 106 */ { 2352,  1, "cg_ev103.akb", { "ev103" }, { 2352 } },
    /* 107 */ { 2353,  5, "cg_ev104.akb", { "ev104", "ev104c", "ev104b", "ev104g", "ev104d" }, { 2353, 2354, 2355, 2356, 2357 } },
    /* 108 */ { 2358,  3, "cg_ev105.akb", { "ev105", "ev105a", "ev105b" }, { 2358, 2359, 2360 } },
    /* 109 */ { 2361,  7, "cg_ev106.akb", { "ev106", "ev106a", "ev106b", "ev106c", "ev106d", "ev106e", "ev106f" }, { 2361, 2362, 2363, 2364, 2365, 2366, 2367 } },
    /* 110 */ { 2368,  2, "cg_ev107.akb", { "ev107", "ev107a" }, { 2368, 2369 } },
    /* 111 */ { 2370,  3, "cg_ev52l.akb", { "ev52l", "ev52m", "ev52n" }, { 2370, 2371, 2372 } },
    /* 112 */ { 2373,  2, "cg_ev108.akb", { "ev108", "ev108a" }, { 2373, 2374 } },
    /* 113 */ { 2375,  1, "cg_ev109.akb", { "ev109" }, { 2375 } },
    /* 114 */ { 2376,  5, "cg_ev110.akb", { "ev110", "ev110a", "ev110b", "ev110c", "ev110d" }, { 2376, 2377, 2378, 2379, 2380 } },
    /* 115 */ { 2381,  3, "cg_ev111.akb", { "ev111", "ev111a", "ev111b" }, { 2381, 2382, 2383 } },
    /* 116 */ { 2384,  7, "cg_ev112.akb", { "ev112", "ev112a", "ev112b", "ev112c", "ev112d", "ev112e", "ev112f" }, { 2384, 2385, 2386, 2387, 2388, 2389, 2390 } },
    /* 117 */ { 2391, 11, "cg_ev113.akb", { "ev113", "ev113a", "ev113aa", "ev113b", "ev113c", "ev113c2", "ev113d", "ev113e", "ev113e2", "ev113g", "ev113f" }, { 2391, 2392, 2393, 2394, 2395, 2396, 2397, 2398, 2399, 2400, 2401 } },
    /* 118 */ { 2402,  4, "cg_ev114.akb", { "ev114", "ev114a", "ev114b", "ev114c" }, { 2402, 2403, 2404, 2405 } },
    /* 119 */ { 2406,  3, "cg_ev115.akb", { "ev115", "ev115a", "ev115c" }, { 2406, 2407, 2408 } },
    /* 120 */ { 2409,  2, "cg_ev116.akb", { "ev116", "ev116a" }, { 2409, 2410 } },
    /* 121 */ { 2411,  6, "cg_ev117.akb", { "ev117", "ev117a", "ev117b", "ev117c", "ev117d", "ev117e" }, { 2411, 2412, 2413, 2414, 2415, 2416 } },
    /* 122 */ { 2417, 16, "cg_ev118d.akb", { "ev118d", "ev118e", "ev118e2", "ev118f", "ev118b", "ev118c", "ev118f2", "ev118h", "ev118i", "ev118j", "ev118k", "ev118l", "ev118m", "ev118n", "ev118o", "ev118p" }, { 2417, 2418, 2419, 2420, 2421, 2422, 2423, 2424, 2425, 2426, 2427, 2428, 2429, 2430, 2431, 2432 } },
    /* 123 */ { 2433,  3, "cg_ev119.akb", { "ev119", "ev119b", "ev119a" }, { 2433, 2434, 2435 } },
    /* 124 */ { 2436,  3, "cg_ev120.akb", { "ev120", "ev120a", "ev120b" }, { 2436, 2437, 2438 } },
    /* 125 */ { 2439,  2, "cg_ev121a.akb", { "ev121a", "ev121" }, { 2439, 2440 } },
    /* 126 */ { 2441,  3, "cg_ev122.akb", { "ev122", "ev122a", "ev122b" }, { 2441, 2442, 2443 } },
    /* 127 */ { 2444,  3, "cg_ev123.akb", { "ev123", "ev123a", "ev123a2" }, { 2444, 2445, 2446 } },
    /* 128 */ { 2447,  1, "cg_ev124.akb", { "ev124" }, { 2447 } },
    /* 129 */ { 2448,  3, "cg_ev125.akb", { "ev125", "ev125a", "ev125b" }, { 2448, 2449, 2450 } },
    /* 130 */ { 2451,  2, "cg_ev126.akb", { "ev126", "ev126a" }, { 2451, 2452 } },
    /* 131 */ { 2453,  2, "cg_ev127.akb", { "ev127", "ev127a" }, { 2453, 2454 } },
    /* 132 */ { 2455,  1, "cg_ev129.akb", { "ev129" }, { 2455 } },
    /* 133 */ { 2456,  1, "cg_ev130.akb", { "ev130" }, { 2456 } },
    /* 134 */ { 2457,  6, "cg_ev131.akb", { "ev131", "ev131a", "ev131c", "ev131b", "ev131e", "ev131f" }, { 2457, 2458, 2459, 2460, 2461, 2462 } },
    /* 135 */ { 2463,  2, "cg_ev132a.akb", { "ev132a", "ev132" }, { 2463, 2464 } },
    /* 136 */ { 2465,  4, "cg_ev133.akb", { "ev133", "ev133a", "ev133b", "ev133c" }, { 2465, 2466, 2467, 2468 } },
    /* 137 */ { 2469,  2, "cg_ev134.akb", { "ev134", "ev134a" }, { 2469, 2470 } },
    /* 138 */ { 2471,  6, "cg_ev135.akb", { "ev135", "ev135a2", "ev135a", "ev135b", "ev135d", "ev135e" }, { 2471, 2472, 2473, 2474, 2476, 2477 } },
    /* 139 */ { 2478,  6, "cg_ev136.akb", { "ev136", "ev136a", "ev136b", "ev136d", "ev136c", "ev136e" }, { 2478, 2479, 2480, 2481, 2482, 2483 } },
    /* 140 */ { 2484,  1, "cg_ev137.akb", { "ev137" }, { 2484 } },
    /* 141 */ { 2485,  1, "cg_ev138.akb", { "ev138" }, { 2485 } },
    /* 142 */ { 2486,  3, "cg_ev139.akb", { "ev139", "ev139a", "ev139b" }, { 2486, 2487, 2488 } },
    /* 143 */ { 2489,  4, "cg_ev140.akb", { "ev140", "ev140a", "ev140b", "ev140c" }, { 2489, 2490, 2491, 2492 } },
    /* 144 */ { 2493,  1, "cg_ev141.akb", { "ev141" }, { 2493 } },
    /* 145 */ { 2494,  1, "cg_ev142.akb", { "ev142" }, { 2494 } },
    /* 146 */ { 2495,  4, "cg_ev143.akb", { "ev143", "ev143b", "ev143c", "ev143a" }, { 2495, 2496, 2497, 2498 } },
    /* 147 */ { 2499,  4, "cg_ev144.akb", { "ev144", "ev144a", "ev144b", "ev144c" }, { 2499, 2500, 2501, 2502 } },
    /* 148 */ { 2503,  1, "cg_ev145.akb", { "ev145" }, { 2503 } },
    /* 149 */ { 2504,  1, "cg_ev146.akb", { "ev146" }, { 2504 } },
    /* 150 */ { 2505,  1, "cg_ev148.akb", { "ev148" }, { 2505 } },
    /* 151 */ { 2506,  1, "cg_ev147.akb", { "ev147" }, { 2506 } },
    /* 152 */ { 2507,  1, "cg_end.akb", { "cg_end" }, { 2507 } }
};

/* Exact 104 scenes (8 pages x 13 slots); note flag 3277 is skipped between idx 76 and 77 */
static const Ai6DebrisScene AI6_DEBRIS_MAYBE_UNUSED k_debris_scenes[AI6_DEBRIS_SCENE_COUNT] = {
    /*   0 (p0,s 0) */ { 3200, 2, "sn_01.akb" },
    /*   1 (p0,s 1) */ { 3201, 2, "sn_02.akb" },
    /*   2 (p0,s 2) */ { 3202, 2, "sn_03.akb" },
    /*   3 (p0,s 3) */ { 3203, 2, "sn_04.akb" },
    /*   4 (p0,s 4) */ { 3204, 1, "sn_05.akb" },
    /*   5 (p0,s 5) */ { 3205, 1, "sn_06.akb" },
    /*   6 (p0,s 6) */ { 3206, 1, "sn_07.akb" },
    /*   7 (p0,s 7) */ { 3207, 2, "sn_08.akb" },
    /*   8 (p0,s 8) */ { 3208, 2, "sn_09.akb" },
    /*   9 (p0,s 9) */ { 3209, 2, "sn_10.akb" },
    /*  10 (p0,s10) */ { 3210, 3, "sn_11.akb" },
    /*  11 (p0,s11) */ { 3211, 1, "sn_12.akb" },
    /*  12 (p0,s12) */ { 3212, 1, "sn_13.akb" },
    /*  13 (p1,s 0) */ { 3213, 2, "sn_14.akb" },
    /*  14 (p1,s 1) */ { 3214, 1, "sn_15.akb" },
    /*  15 (p1,s 2) */ { 3215, 2, "sn_16.akb" },
    /*  16 (p1,s 3) */ { 3216, 3, "sn_17.akb" },
    /*  17 (p1,s 4) */ { 3217, 3, "sn_17a.akb" },
    /*  18 (p1,s 5) */ { 3218, 2, "sn_17b.akb" },
    /*  19 (p1,s 6) */ { 3219, 1, "sn_18.akb" },
    /*  20 (p1,s 7) */ { 3220, 1, "sn_19.akb" },
    /*  21 (p1,s 8) */ { 3221, 1, "sn_20.akb" },
    /*  22 (p1,s 9) */ { 3222, 5, "sn_20a.akb" },
    /*  23 (p1,s10) */ { 3223, 4, "sn_21.akb" },
    /*  24 (p1,s11) */ { 3224, 2, "sn_22.akb" },
    /*  25 (p1,s12) */ { 3225, 3, "sn_23.akb" },
    /*  26 (p2,s 0) */ { 3226, 3, "sn_24.akb" },
    /*  27 (p2,s 1) */ { 3227, 4, "sn_25.akb" },
    /*  28 (p2,s 2) */ { 3228, 5, "sn_26.akb" },
    /*  29 (p2,s 3) */ { 3229, 2, "sn_27.akb" },
    /*  30 (p2,s 4) */ { 3230, 3, "sn_28.akb" },
    /*  31 (p2,s 5) */ { 3231, 2, "sn_29.akb" },
    /*  32 (p2,s 6) */ { 3232, 2, "sn_30.akb" },
    /*  33 (p2,s 7) */ { 3233, 3, "sn_31.akb" },
    /*  34 (p2,s 8) */ { 3234, 3, "sn_32.akb" },
    /*  35 (p2,s 9) */ { 3235, 3, "sn_33.akb" },
    /*  36 (p2,s10) */ { 3236, 2, "sn_34.akb" },
    /*  37 (p2,s11) */ { 3237, 3, "sn_35.akb" },
    /*  38 (p2,s12) */ { 3238, 3, "sn_36.akb" },
    /*  39 (p3,s 0) */ { 3239, 3, "sn_38.akb" },
    /*  40 (p3,s 1) */ { 3240, 3, "sn_39.akb" },
    /*  41 (p3,s 2) */ { 3241, 3, "sn_40.akb" },
    /*  42 (p3,s 3) */ { 3242, 3, "sn_40a.akb" },
    /*  43 (p3,s 4) */ { 3243, 2, "sn_41.akb" },
    /*  44 (p3,s 5) */ { 3244, 3, "sn_41a.akb" },
    /*  45 (p3,s 6) */ { 3245, 2, "sn_42.akb" },
    /*  46 (p3,s 7) */ { 3246, 2, "sn_43.akb" },
    /*  47 (p3,s 8) */ { 3247, 2, "sn_43a.akb" },
    /*  48 (p3,s 9) */ { 3248, 2, "sn_43b.akb" },
    /*  49 (p3,s10) */ { 3249, 3, "sn_44.akb" },
    /*  50 (p3,s11) */ { 3250, 3, "sn_45.akb" },
    /*  51 (p3,s12) */ { 3251, 2, "sn_46.akb" },
    /*  52 (p4,s 0) */ { 3252, 2, "sn_47.akb" },
    /*  53 (p4,s 1) */ { 3253, 2, "sn_48.akb" },
    /*  54 (p4,s 2) */ { 3254, 2, "sn_49.akb" },
    /*  55 (p4,s 3) */ { 3255, 2, "sn_50.akb" },
    /*  56 (p4,s 4) */ { 3256, 2, "sn_51.akb" },
    /*  57 (p4,s 5) */ { 3257, 2, "sn_52.akb" },
    /*  58 (p4,s 6) */ { 3258, 2, "sn_53.akb" },
    /*  59 (p4,s 7) */ { 3259, 3, "sn_54.akb" },
    /*  60 (p4,s 8) */ { 3260, 2, "sn_55.akb" },
    /*  61 (p4,s 9) */ { 3261, 3, "sn_56.akb" },
    /*  62 (p4,s10) */ { 3262, 2, "sn_57.akb" },
    /*  63 (p4,s11) */ { 3263, 3, "sn_59.akb" },
    /*  64 (p4,s12) */ { 3264, 3, "sn_60.akb" },
    /*  65 (p5,s 0) */ { 3265, 2, "sn_61.akb" },
    /*  66 (p5,s 1) */ { 3266, 2, "sn_62.akb" },
    /*  67 (p5,s 2) */ { 3267, 2, "sn_62a.akb" },
    /*  68 (p5,s 3) */ { 3268, 2, "sn_63.akb" },
    /*  69 (p5,s 4) */ { 3269, 2, "sn_64.akb" },
    /*  70 (p5,s 5) */ { 3270, 2, "sn_65.akb" },
    /*  71 (p5,s 6) */ { 3271, 2, "sn_66.akb" },
    /*  72 (p5,s 7) */ { 3272, 3, "sn_67.akb" },
    /*  73 (p5,s 8) */ { 3273, 2, "sn_68.akb" },
    /*  74 (p5,s 9) */ { 3274, 3, "sn_69.akb" },
    /*  75 (p5,s10) */ { 3275, 2, "sn_70.akb" },
    /*  76 (p5,s11) */ { 3276, 3, "sn_71.akb" },
    /*  77 (p5,s12) */ { 3278, 3, "sn_72.akb" },
    /*  78 (p6,s 0) */ { 3279, 2, "sn_73.akb" },
    /*  79 (p6,s 1) */ { 3280, 2, "sn_74.akb" },
    /*  80 (p6,s 2) */ { 3281, 2, "sn_75.akb" },
    /*  81 (p6,s 3) */ { 3282, 2, "sn_76.akb" },
    /*  82 (p6,s 4) */ { 3283, 2, "sn_77.akb" },
    /*  83 (p6,s 5) */ { 3284, 2, "sn_78.akb" },
    /*  84 (p6,s 6) */ { 3285, 2, "sn_79.akb" },
    /*  85 (p6,s 7) */ { 3286, 3, "sn_80.akb" },
    /*  86 (p6,s 8) */ { 3287, 2, "sn_81.akb" },
    /*  87 (p6,s 9) */ { 3288, 3, "sn_82.akb" },
    /*  88 (p6,s10) */ { 3289, 2, "sn_83.akb" },
    /*  89 (p6,s11) */ { 3290, 3, "sn_84.akb" },
    /*  90 (p6,s12) */ { 3291, 3, "sn_85.akb" },
    /*  91 (p7,s 0) */ { 3292, 2, "sn_86.akb" },
    /*  92 (p7,s 1) */ { 3293, 2, "sn_87.akb" },
    /*  93 (p7,s 2) */ { 3294, 2, "sn_88.akb" },
    /*  94 (p7,s 3) */ { 3295, 2, "sn_89.akb" },
    /*  95 (p7,s 4) */ { 3296, 2, "sn_90.akb" },
    /*  96 (p7,s 5) */ { 3297, 2, "sn_91.akb" },
    /*  97 (p7,s 6) */ { 3298, 2, "sn_92.akb" },
    /*  98 (p7,s 7) */ { 3299, 3, "sn_93.akb" },
    /*  99 (p7,s 8) */ { 3300, 2, "sn_94.akb" },
    /* 100 (p7,s 9) */ { 3301, 3, "sn_95.akb" },
    /* 101 (p7,s10) */ { 3302, 2, "sn_96.akb" },
    /* 102 (p7,s11) */ { 3303, 3, "sn_97.akb" },
    /* 103 (p7,s12) */ { 3304, 3, "sn_98.akb" }
};

/* Exact 12 music tracks (flags bytes[3110..3121]) */
static const char *const AI6_DEBRIS_MAYBE_UNUSED k_debris_bgms[AI6_DEBRIS_BGM_COUNT] = {
    "01.wav", "02.wav", "03.wav", "04.wav", "05.wav", "06.wav",
    "07.wav", "08.wav", "09.wav", "10.wav", "be_a_Happy.wav", "12.wav"
};

/* Exact 42 movie book preview .mov files (flags bytes[3400..3441]) */
static const char *const AI6_DEBRIS_MAYBE_UNUSED k_debris_movies[AI6_DEBRIS_MOVIE_COUNT] = {
    "EV23.MOV", "EV22A.MOV", "EV34A.MOV", "EV35.MOV", "EV39C.MOV", "EV39D.MOV",
    "EV41A.MOV", "EV42.MOV", "EV43.MOV", "EV46.MOV", "EV47E.MOV", "EV49.MOV",
    "EV51Z.MOV", "EV53A.MOV", "EV54.MOV", "EV56D.MOV", "EV57A.MOV", "EV58B.MOV",
    "EV59.MOV", "EV65A.MOV", "EV67.MOV", "EV68B.MOV", "EV69.MOV", "EV71A.MOV",
    "EV75B.MOV", "EV76.MOV", "EV78.MOV", "EV81B2.MOV", "EV83.MOV", "EV84A.MOV",
    "EV53B.MOV", "EV86A.MOV", "EV87A.MOV", "EV89.MOV", "EV101A.MOV", "EV113D.MOV",
    "EV117B.MOV", "EV118F.MOV", "EV119.MOV", "EV135.MOV", "EV143B.MOV", "EV144A.MOV"
};

/* Exact 129 SC 31 sub 30 movie unlock trigger mappings -> bytes[3400 + idx] = 1 */
static const Ai6DebrisMovTrigger AI6_DEBRIS_MAYBE_UNUSED k_debris_mov_triggers[AI6_DEBRIS_MOV_TRIGGER_COUNT] = {
    {"EV23.MOV", 0}, {"EV22A.MOV", 1}, {"EV22B.MOV", 1}, {"EV22.MOV", 1},
    {"EV34A.MOV", 2}, {"EV35.MOV", 3}, {"EV35A.MOV", 3}, {"EV35B.MOV", 3},
    {"EV35C.MOV", 3}, {"EV39C.MOV", 4}, {"EV39D.MOV", 5}, {"EV41A.MOV", 6},
    {"EV41B.MOV", 6}, {"EV41C.MOV", 6}, {"EV42.MOV", 7}, {"EV42A.MOV", 7},
    {"EV42B.MOV", 7}, {"EV43.MOV", 8}, {"EV43B.MOV", 8}, {"EV43A.MOV", 8},
    {"EV46.MOV", 9}, {"EV47E.MOV", 10}, {"EV47.MOV", 10}, {"EV47C.MOV", 10},
    {"EV49.MOV", 11}, {"EV51Z.MOV", 12}, {"EV51.MOV", 12}, {"EV53A.MOV", 13},
    {"EV53.MOV", 13}, {"EV54.MOV", 14}, {"EV54A.MOV", 14}, {"EV54B.MOV", 14},
    {"EV56D.MOV", 15}, {"EV56C.MOV", 15}, {"EV57A.MOV", 16}, {"EV58B.MOV", 17},
    {"EV58D.MOV", 17}, {"EV59.MOV", 18}, {"EV59A.MOV", 18}, {"EV65A.MOV", 19},
    {"EV65.MOV", 19}, {"EV67.MOV", 20}, {"EV67A.MOV", 20}, {"EV67C.MOV", 20},
    {"EV68B.MOV", 21}, {"EV68D.MOV", 21}, {"EV68CA.MOV", 21}, {"EV68E.MOV", 21},
    {"EV68F.MOV", 21}, {"EV68L.MOV", 21}, {"EV68H.MOV", 21}, {"EV68I.MOV", 21},
    {"EV68G.MOV", 21}, {"EV68E2.MOV", 21}, {"EV68O.MOV", 21}, {"EV68I2.MOV", 21},
    {"EV68H2.MOV", 21}, {"EV68F2.MOV", 21}, {"EV68Q.MOV", 21}, {"EV68L2.MOV", 21},
    {"EV68HA.MOV", 21}, {"EV68P.MOV", 21}, {"EV69.MOV", 22}, {"EV69A.MOV", 22},
    {"EV69B.MOV", 22}, {"EV71A.MOV", 23}, {"EV71B.MOV", 23}, {"EV71C.MOV", 23},
    {"EV71D.MOV", 23}, {"EV75B.MOV", 24}, {"EV76.MOV", 25}, {"EV78.MOV", 26},
    {"EV78A.MOV", 26}, {"EV81B2.MOV", 27}, {"EV81A.MOV", 27}, {"EV81B.MOV", 27},
    {"EV83.MOV", 28}, {"EV83A.MOV", 28}, {"EV83B.MOV", 28}, {"EV84A.MOV", 29},
    {"EV84.MOV", 29}, {"EV84B.MOV", 29}, {"EV84C.MOV", 29}, {"EV84D.MOV", 29},
    {"EV53B.MOV", 30}, {"EV53C.MOV", 30}, {"EV53D.MOV", 30}, {"EV53F.MOV", 30},
    {"EV86A.MOV", 31}, {"EV86.MOV", 31}, {"EV86B.MOV", 31}, {"EV86C.MOV", 31},
    {"EV87A.MOV", 32}, {"EV87C.MOV", 32}, {"EV87D.MOV", 32}, {"EV87E.MOV", 32},
    {"EV87F.MOV", 32}, {"EV87G.MOV", 32}, {"EV87H.MOV", 32}, {"EV87I.MOV", 32},
    {"EV89.MOV", 33}, {"EV89A.MOV", 33}, {"EV89B.MOV", 33}, {"EV101A.MOV", 34},
    {"EV113D.MOV", 35}, {"EV113E2.MOV", 35}, {"EV117B.MOV", 36}, {"EV117C.MOV", 36},
    {"EV117E.MOV", 36}, {"EV118F.MOV", 37}, {"EV118E.MOV", 37}, {"EV118E2.MOV", 37},
    {"EV118I.MOV", 37}, {"EV118J.MOV", 37}, {"EV118K.MOV", 37}, {"EV119.MOV", 38},
    {"EV119B.MOV", 38}, {"EV119A.MOV", 38}, {"EV135.MOV", 39}, {"EV135A.MOV", 39},
    {"EV135B.MOV", 39}, {"EV135C.MOV", 39}, {"EV135E.MOV", 39}, {"EV143B.MOV", 40},
    {"EV143C.MOV", 40}, {"EV143A.MOV", 40}, {"EV144A.MOV", 41}, {"EV144B.MOV", 41},
    {"EV144C.MOV", 41}
};

/* Strip optional directory prefix and optional extension into dst; returns length. */
static inline size_t ai6_debris_strip_stem(const char *name, const char *opt_ext, char *dst, size_t cap) {
    if (!name || !dst || cap == 0) return 0;
    const char *base = name;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    size_t len = strlen(base);
    if (len >= cap) len = cap - 1;
    memcpy(dst, base, len);
    dst[len] = '\0';
    if (opt_ext) {
        size_t elen = strlen(opt_ext);
        if (len > elen && strcasecmp(dst + len - elen, opt_ext) == 0) {
            len -= elen;
            dst[len] = '\0';
        }
    }
    return len;
}

/* Lookup CG unlock flag (2000..2510) for SC 31 sub 29; returns -1 if unknown or cg_end. */
static inline int ai6_debris_lookup_cg_flag(const char *name) {
    char stem[64];
    if (ai6_debris_strip_stem(name, ".akb", stem, sizeof(stem)) == 0) return -1;
    if (strcasecmp(stem, "cg_end") == 0) return -1;
    if (strcasecmp(stem, "ev135c") == 0) return 2475;
    if (strcasecmp(stem, "ev112g") == 0) return 2510;
    for (int g = 0; g < AI6_DEBRIS_CG_GROUP_COUNT; g++) {
        const Ai6DebrisCgGroup *grp = &k_debris_cg_groups[g];
        for (int k = 0; k < (int)grp->var_count; k++) {
            if (grp->stems[k] && strcasecmp(stem, grp->stems[k]) == 0) {
                return (int)grp->flags[k];
            }
        }
    }
    return -1;
}

/* Lookup Movie unlock flag (3400..3441) for SC 31 sub 30; returns -1 if unknown. */
static inline int ai6_debris_lookup_mov_flag(const char *name) {
    char stem[64];
    if (ai6_debris_strip_stem(name, ".mov", stem, sizeof(stem)) == 0) return -1;
    for (int i = 0; i < AI6_DEBRIS_MOV_TRIGGER_COUNT; i++) {
        char tstem[64];
        ai6_debris_strip_stem(k_debris_mov_triggers[i].name, ".mov", tstem, sizeof(tstem));
        if (strcasecmp(stem, tstem) == 0) {
            return 3400 + (int)k_debris_mov_triggers[i].idx;
        }
    }
    return -1;
}

#endif /* AI6_DEBRIS_TABLES_H */

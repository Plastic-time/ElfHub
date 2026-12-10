/* Auto-generated from gatenkei (Boku no Kanojo wa Gatenkei) AI6WIN.exe binary tables. */
#ifndef AI6_GATENKEI_TABLES_H
#define AI6_GATENKEI_TABLES_H

#include <stdint.h>
#include <string.h>
#include <strings.h>

#define AI6_GATENKEI_CG_GROUP_COUNT 98
#define AI6_GATENKEI_CG_MAX_VARS    10
#define AI6_GATENKEI_SCENE_COUNT    75

typedef struct {
    uint16_t    main_flag;
    const char *var_sheet;
    uint8_t     var_count;
    const char *stems[AI6_GATENKEI_CG_MAX_VARS];
    uint16_t    flags[AI6_GATENKEI_CG_MAX_VARS];
} Ai6GatenkeiCgGroup;

typedef struct {
    uint16_t    flag;
    const char *thumb;
    uint8_t     frames;
} Ai6GatenkeiSceneItem;

static const Ai6GatenkeiCgGroup k_gatenkei_cg_groups[AI6_GATENKEI_CG_GROUP_COUNT] = {
    { 3200, "cg_ev16.akb", 1, { "ev16", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3200, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3202, "cg_ev17.akb", 2, { "ev17", "ev17a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3202, 3203, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3207, "cg_ev04.akb", 3, { "ev04", "ev04a", "ev04b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3207, 3208, 3209, 0, 0, 0, 0, 0, 0, 0 } },
    { 3210, "cg_ev05.akb", 1, { "ev05", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3210, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3459, "cg_bg10.akb", 1, { "bg10", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3459, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3211, "cg_ev06.akb", 7, { "ev06", "ev06a", "ev06b", "ev06c", "ev06d", "ev06e", "ev06f", NULL, NULL, NULL }, { 3211, 3212, 3213, 3214, 3215, 3216, 3217, 0, 0, 0 } },
    { 3218, "cg_ev00.akb", 5, { "ev00", "ev00a", "ev00b", "ev00c", "ev00d", NULL, NULL, NULL, NULL, NULL }, { 3218, 3219, 3220, 3448, 3221, 0, 0, 0, 0, 0 } },
    { 3222, "cg_ev07.akb", 1, { "ev07", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3222, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3223, "cg_ev08.akb", 2, { "ev08", "ev08a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3223, 3224, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3457, "cg_ev09.akb", 2, { "ev09", "ev09a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3457, 3458, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3225, "cg_ev10.akb", 2, { "ev10", "ev10a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3225, 3226, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3227, "cg_ev11.akb", 10, { "ev11", "ev11a", "ev11c", "ev11b", "ev11aa", "ev11d", "ev11e", "ev11f", "ev11g", "ev11h" }, { 3227, 3228, 3229, 3230, 3231, 3232, 3233, 3234, 3235, 3236 } },
    { 3237, "cg_ev12.akb", 1, { "ev12", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3237, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3238, "cg_ev13.akb", 2, { "ev13", "ev13a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3238, 3239, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3240, "cg_ev14.akb", 1, { "ev14", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3240, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3241, "cg_ev15.akb", 10, { "ev15", "ev15a", "ev15b", "ev15c", "ev15e", "ev15d", "ev15f", "ev15g", "ev15h", "ev15j" }, { 3241, 3242, 3243, 3244, 3245, 3246, 3247, 3248, 3249, 3250 } },
    { 3460, "cg_bg14.akb", 1, { "bg14", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3460, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3251, "cg_ev18.akb", 9, { "ev18", "ev18a", "ev18a_sub1", "ev18a_sub2", "ev18a_sub3", "ev18b", "ev18c", "ev18d", "ev18e", NULL }, { 3251, 3252, 3253, 3254, 3255, 3256, 3257, 3258, 3259, 0 } },
    { 3261, "cg_ev19.akb", 8, { "ev19", "ev19a", "ev19b", "ev19d", "ev19c", "ev19e", "ev19f", "ev19g", NULL, NULL }, { 3261, 3262, 3263, 3264, 3265, 3266, 3267, 3268, 0, 0 } },
    { 3269, "cg_ev20.akb", 1, { "ev20", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3269, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3270, "cg_ev23.akb", 7, { "ev23", "ev23a", "ev23b", "ev23d", "ev23c", "ev23ba", "ev23e", NULL, NULL, NULL }, { 3270, 3271, 3272, 3274, 3273, 3275, 3276, 0, 0, 0 } },
    { 3277, "cg_ev21.akb", 2, { "ev21", "ev21a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3277, 3278, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3279, "cg_ev22.akb", 7, { "ev22", "ev22e", "ev22a", "ev22b", "ev22c", "ev22d", "ev22aa", NULL, NULL, NULL }, { 3279, 3449, 3280, 3281, 3282, 3283, 3284, 0, 0, 0 } },
    { 3285, "cg_ev24.akb", 5, { "ev24", "ev24a", "ev24b", "ev24c", "ev24z", NULL, NULL, NULL, NULL, NULL }, { 3285, 3286, 3287, 3288, 3289, 0, 0, 0, 0, 0 } },
    { 3290, "cg_ev25.akb", 1, { "ev25", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3290, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3291, "cg_ev26.akb", 1, { "ev26", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3291, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3292, "cg_ev28.akb", 1, { "ev28", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3292, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3293, "cg_ev29.akb", 1, { "ev29", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3293, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3294, "cg_ev31.akb", 2, { "ev31", "ev31a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3294, 3295, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3296, "cg_ev32.akb", 1, { "ev32", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3296, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3297, "cg_ev33.akb", 3, { "ev33", "ev33a", "ev33b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3297, 3298, 3299, 0, 0, 0, 0, 0, 0, 0 } },
    { 3300, "cg_ev34.akb", 8, { "ev34", "ev34e", "ev34a", "ev34b", "ev34c", "ev34h", "ev34i", "ev34a_poti", NULL, NULL }, { 3300, 3301, 3302, 3303, 3304, 3306, 3307, 3308, 0, 0 } },
    { 3309, "cg_ev35.akb", 2, { "ev35", "ev35a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3309, 3310, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3311, "cg_ev53.akb", 1, { "ev53", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3311, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3312, "cg_ev36.akb", 1, { "ev36", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3312, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3313, "cg_ev37.akb", 1, { "ev37", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3313, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3314, "cg_ev38.akb", 4, { "ev38", "ev38a", "ev38b", "ev38c", NULL, NULL, NULL, NULL, NULL, NULL }, { 3314, 3315, 3316, 3317, 0, 0, 0, 0, 0, 0 } },
    { 3201, "cg_ev16_2016.akb", 1, { "ev16_2016", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3201, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3204, "cg_ev17_2016.akb", 3, { "ev17_2016", "ev17a_2016", "ev17b_2016", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3204, 3205, 3206, 0, 0, 0, 0, 0, 0, 0 } },
    { 3260, "cg_ev18_2016.akb", 1, { "ev18_2016", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3260, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3318, "cg_ev39.akb", 3, { "ev39", "ev39a", "ev39b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3318, 3319, 3320, 0, 0, 0, 0, 0, 0, 0 } },
    { 3321, "cg_ev40.akb", 1, { "ev40", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3321, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3323, "cg_ev41.akb", 1, { "ev41", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3323, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3325, "cg_ev42.akb", 1, { "ev42", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3325, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3326, "cg_ev43.akb", 1, { "ev43", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3326, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3327, "cg_ev44.akb", 1, { "ev44", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3327, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3328, "cg_ev45.akb", 3, { "ev45", "ev45a", "ev45b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3328, 3329, 3330, 0, 0, 0, 0, 0, 0, 0 } },
    { 3331, "cg_ev48.akb", 2, { "ev48", "ev48a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3331, 3332, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3333, "cg_ev49.akb", 2, { "ev49", "ev49a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3333, 3334, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3335, "cg_ev46c.akb", 3, { "ev46c", "ev46d", "ev46e", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3335, 3336, 3337, 0, 0, 0, 0, 0, 0, 0 } },
    { 3338, "cg_ev46.akb", 3, { "ev46", "ev46a", "ev46b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3338, 3339, 3340, 0, 0, 0, 0, 0, 0, 0 } },
    { 3341, "cg_ev47.akb", 1, { "ev47", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3341, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3342, "cg_ev50.akb", 1, { "ev50", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3342, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3343, "cg_ev51.akb", 1, { "ev51", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3343, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3345, "cg_ev52.akb", 3, { "ev52", "ev52a", "ev52b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3345, 3346, 3347, 0, 0, 0, 0, 0, 0, 0 } },
    { 3348, "cg_ev54.akb", 1, { "ev54", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3348, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3349, "cg_ev55.akb", 6, { "ev55", "ev55a", "ev55b", "ev55ba", "ev55c", "ev55d", NULL, NULL, NULL, NULL }, { 3349, 3351, 3352, 3353, 3354, 3355, 0, 0, 0, 0 } },
    { 3356, "cg_ev56.akb", 2, { "ev56", "ev56a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3356, 3357, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3358, "cg_ev57.akb", 2, { "ev57", "ev57a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3358, 3359, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3360, "cg_ev58.akb", 4, { "ev58", "ev58a", "ev58c", "ev58b", NULL, NULL, NULL, NULL, NULL, NULL }, { 3360, 3361, 3362, 3363, 0, 0, 0, 0, 0, 0 } },
    { 3364, "cg_ev30.akb", 1, { "ev30", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3364, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3365, "cg_ev59.akb", 4, { "ev59", "ev59a", "ev59b", "ev59c", NULL, NULL, NULL, NULL, NULL, NULL }, { 3365, 3366, 3367, 3368, 0, 0, 0, 0, 0, 0 } },
    { 3369, "cg_ev60.akb", 1, { "ev60", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3369, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3370, "cg_ev61.akb", 2, { "ev61", "ev61a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3370, 3371, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3372, "cg_ev62.akb", 3, { "ev62", "ev62a", "ev62b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3372, 3373, 3374, 0, 0, 0, 0, 0, 0, 0 } },
    { 3375, "cg_ev27.akb", 1, { "ev27", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3375, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3376, "cg_ev63.akb", 3, { "ev63", "ev63ba", "ev63b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3376, 3377, 3378, 0, 0, 0, 0, 0, 0, 0 } },
    { 3455, "cg_ev64a.akb", 2, { "ev64", "ev64a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3455, 3379, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3381, "cg_ev66.akb", 9, { "ev66", "ev66a", "ev66i", "ev66e", "ev66f", "ev66b", "ev66g", "ev66h", "ev66d", NULL }, { 3381, 3382, 3450, 3383, 3384, 3385, 3386, 3387, 3388, 0 } },
    { 3389, "cg_ev65.akb", 3, { "ev65", "ev65b", "ev65a", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3389, 3451, 3390, 0, 0, 0, 0, 0, 0, 0 } },
    { 3391, "cg_ev67.akb", 5, { "ev67", "ev67a", "ev67b", "ev65", "ev65a", NULL, NULL, NULL, NULL, NULL }, { 3391, 3392, 3393, 3389, 3390, 0, 0, 0, 0, 0 } },
    { 3394, "cg_ev68.akb", 1, { "ev68", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3394, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3395, "cg_ev69.akb", 2, { "ev69", "ev69a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3395, 3396, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3397, "cg_ev70.akb", 1, { "ev70", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3397, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3398, "cg_ev71.akb", 3, { "ev71", "ev71a", "ev71b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3398, 3399, 3400, 0, 0, 0, 0, 0, 0, 0 } },
    { 3401, "cg_ev72.akb", 1, { "ev72", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3401, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3402, "cg_ev73.akb", 3, { "ev73", "ev73a", "ev73b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3402, 3452, 3453, 0, 0, 0, 0, 0, 0, 0 } },
    { 3403, "cg_ev74.akb", 2, { "ev74", "ev74a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3403, 3404, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3344, "cg_ev51a.akb", 1, { "ev51a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3344, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3405, "cg_ev75.akb", 3, { "ev75", "ev75a", "ev75b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3405, 3406, 3407, 0, 0, 0, 0, 0, 0, 0 } },
    { 3408, "cg_ev76.akb", 3, { "ev76", "ev76a", "ev76b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3408, 3409, 3410, 0, 0, 0, 0, 0, 0, 0 } },
    { 3411, "cg_ev77.akb", 2, { "ev77", "ev77a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3411, 3412, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3322, "cg_ev40a.akb", 1, { "ev40a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3322, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3413, "cg_ev78.akb", 1, { "ev78", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3413, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3414, "cg_ev79.akb", 10, { "ev79", "ev79a", "ev79b", "ev79c", "ev79d", "ev79e", "ev79f", "ev79g", "ev79h", "ev79z" }, { 3414, 3415, 3416, 3417, 3418, 3419, 3420, 3421, 3422, 3423 } },
    { 3380, "cg_ev64b.akb", 2, { "ev64b", "ev64c", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3380, 3456, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3424, "cg_ev80.akb", 2, { "ev80", "ev80a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3424, 3425, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3426, "cg_ev81.akb", 2, { "ev81", "ev81a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3426, 3427, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3428, "cg_ev82.akb", 2, { "ev82", "ev82a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3428, 3429, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3324, "cg_ev41a.akb", 1, { "ev41a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3324, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3430, "cg_ev83.akb", 2, { "ev83", "ev83a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3430, 3431, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3432, "cg_ev84.akb", 2, { "ev84", "ev84a", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3432, 3433, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3434, "cg_ev85.akb", 1, { "ev85", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3434, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3435, "cg_ev86.akb", 1, { "ev86", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3435, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3436, "cg_ev87.akb", 1, { "ev87", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3436, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
    { 3437, "cg_ev88.akb", 3, { "ev88", "ev88a", "ev88b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3437, 3438, 3439, 0, 0, 0, 0, 0, 0, 0 } },
    { 3454, "cg_ev89.akb", 6, { "ev89e", "ev89", "ev89a", "ev89b", "ev89c", "ev89d", NULL, NULL, NULL, NULL }, { 3454, 3440, 3441, 3442, 3443, 3444, 0, 0, 0, 0 } },
    { 3445, "cg_ev90.akb", 3, { "ev90", "ev90a", "ev90b", NULL, NULL, NULL, NULL, NULL, NULL, NULL }, { 3445, 3446, 3447, 0, 0, 0, 0, 0, 0, 0 } },
};

static const Ai6GatenkeiSceneItem k_gatenkei_scenes[AI6_GATENKEI_SCENE_COUNT] = {
    { 3800, "sn_01.akb", 4 },
    { 3801, "sn_02.akb", 4 },
    { 3802, "sn_03.akb", 4 },
    { 3916, "sn_03a.akb", 4 },
    { 3803, "sn_04.akb", 4 },
    { 3920, "sn_04a.akb", 4 },
    { 3804, "sn_05.akb", 4 },
    { 3805, "sn_06.akb", 4 },
    { 3869, "sn_06a.akb", 4 },
    { 3806, "sn_07.akb", 4 },
    { 3807, "sn_08.akb", 4 },
    { 3917, "sn_08a.akb", 4 },
    { 3808, "sn_09.akb", 4 },
    { 3809, "sn_10.akb", 4 },
    { 3810, "sn_11.akb", 4 },
    { 3811, "sn_12.akb", 4 },
    { 3812, "sn_13.akb", 4 },
    { 3813, "sn_14.akb", 4 },
    { 3814, "sn_15.akb", 4 },
    { 3815, "sn_16.akb", 4 },
    { 3918, "sn_16a.akb", 4 },
    { 3816, "sn_17.akb", 4 },
    { 3817, "sn_18.akb", 4 },
    { 3818, "sn_19.akb", 4 },
    { 3819, "sn_20.akb", 4 },
    { 3915, "sn_20a.akb", 4 },
    { 3820, "sn_21.akb", 4 },
    { 3821, "sn_22.akb", 4 },
    { 3822, "sn_23.akb", 4 },
    { 3919, "sn_23a.akb", 4 },
    { 3823, "sn_24.akb", 4 },
    { 3824, "sn_25.akb", 4 },
    { 3825, "sn_26.akb", 4 },
    { 3826, "sn_27.akb", 4 },
    { 3827, "sn_28.akb", 4 },
    { 3828, "sn_29.akb", 4 },
    { 3829, "sn_30.akb", 4 },
    { 3830, "sn_31.akb", 4 },
    { 3831, "sn_32.akb", 4 },
    { 3832, "sn_33.akb", 4 },
    { 3833, "sn_34.akb", 4 },
    { 3834, "sn_35.akb", 4 },
    { 3835, "sn_36.akb", 4 },
    { 3836, "sn_37.akb", 4 },
    { 3837, "sn_38.akb", 4 },
    { 3838, "sn_39.akb", 4 },
    { 3839, "sn_40.akb", 4 },
    { 3840, "sn_41.akb", 4 },
    { 3841, "sn_42.akb", 4 },
    { 3842, "sn_43.akb", 4 },
    { 3843, "sn_44.akb", 4 },
    { 3921, "sn_44a.akb", 4 },
    { 3844, "sn_45.akb", 4 },
    { 3845, "sn_46.akb", 4 },
    { 3846, "sn_47.akb", 4 },
    { 3847, "sn_48.akb", 4 },
    { 3848, "sn_49.akb", 4 },
    { 3849, "sn_50.akb", 4 },
    { 3850, "sn_51.akb", 4 },
    { 3851, "sn_52.akb", 4 },
    { 3852, "sn_53.akb", 4 },
    { 3853, "sn_54.akb", 4 },
    { 3854, "sn_55.akb", 4 },
    { 3867, "sn_55a.akb", 4 },
    { 3855, "sn_56.akb", 4 },
    { 3868, "sn_56a.akb", 4 },
    { 3856, "sn_57.akb", 4 },
    { 3857, "sn_58.akb", 4 },
    { 3858, "sn_59.akb", 4 },
    { 3859, "sn_60.akb", 4 },
    { 3860, "sn_61.akb", 4 },
    { 3861, "sn_62.akb", 4 },
    { 3922, "sn_62a.akb", 4 },
    { 3862, "sn_63.akb", 4 },
    { 3863, "sn_64.akb", 4 },
};

static inline int ai6_gatenkei_lookup_cg_flag(const char *name) {
    if (!name || !name[0]) return -1;
    const char *base = name;
    for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    char stem[64];
    size_t len = 0;
    while (base[len] && base[len] != '.' && len + 1 < sizeof(stem)) { stem[len] = base[len]; len++; }
    stem[len] = '\0';
    for (int g = 0; g < AI6_GATENKEI_CG_GROUP_COUNT; g++) {
        const Ai6GatenkeiCgGroup *grp = &k_gatenkei_cg_groups[g];
        for (int k = 0; k < (int)grp->var_count; k++) {
            if (grp->stems[k] && strcasecmp(grp->stems[k], stem) == 0) {
                return (int)grp->flags[k];
            }
        }
    }
    return -1;
}

#endif /* AI6_GATENKEI_TABLES_H */

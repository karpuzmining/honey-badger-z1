#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zcash_hashrate.h"
#include "zcash_stratum.h"

#define S 1000000LL

static void near(double actual, double expected)
{
    double tolerance = fabs(expected) * 0.00001;
    if (tolerance < 0.00001) tolerance = 0.00001;
    if (!isfinite(actual) || fabs(actual - expected) > tolerance) {
        fprintf(stderr, "expected %.6f, got %.6f\n", expected, actual);
        exit(1);
    }
}

static void target_for(double difficulty, uint8_t out[32])
{
    /* Convert difficulty to a big-endian byte target. */
    double t = ldexp(1.0, 243) / difficulty;
    for (int i = 0; i < 32; i++) {
        double unit = ldexp(1.0, 248 - 8 * i);
        double byte = floor(t / unit);
        if (byte > 255.0) byte = 255.0;
        out[i] = (uint8_t)byte;
        t -= byte * unit;
    }
}

static void clear(zcash_hashrate_t * h)
{
    memset(h, 0, sizeof(*h));
}

/* Recorded 926e0b4 run: milliseconds after first dispatch, plus one.
 * Negative values denote invalid solutions. */
static const int32_t recorded_run[] = {
    622, 840, 1147, 1542, -2468, 4088, 7195, 7518, 7620, 7745,
    9412, 13180, -13844, 16864, 17342, 22646, 23037, 23499, 24213, 26656,
    30336, 31669, 32190, 32497, 36104, 37914, 38151, 38275, 38516, 40079,
    43627, 43852, -43941, 46789, 50142, 52944, 53495, 54019, 54572, -54864,
    55450, 56803, 57196, 57822, 59651, 59770, 61393, 61527, 61648, 63052,
    66681, 68463, 70621, 74430, 79989, 82221, 83268, 85558, 89922, 94823,
    95709, 96345, 101016, 102226, 102791, 104046, 104204, 104767, 107662, 107976,
    108255, 110174, 111052, 112062, 115041, 115155, 116780, 117197, 117319, 119771,
    120254, 122527, 123231, 123683, 126954, 127135, 129977, 132843, 133222, 133997,
    139912, 140689, 142269, 142439, 143626, 143882, 144612, 149632, 149825, 150074,
    152149, 163605, 164881, 166907, 167385, 175832, 176251, 179539, 180053, 180572,
    182656, 185051, 185361, 185698, 185815, 185866, 186895, 187920, 189893, 191410,
    191780, 193951, 194997, 195103, 195212, 196004, 196732, 201766, 202482, 202604,
    206319, 207007, 208752, 209624, 211804, 211916, 212104, 212502, 213487, -215194,
    215747, 216103, 216153, 217442, 218166, 219250, 220275, -220363, 220760, 220889,
    225394, 225954, 228473, 228589, 228771, 231053, 231728, 233395, 240018, 243144,
    243264, 243423, 243587, 245041, 245166, 245370, 245968, 250846, 251040, 253448,
    256627, 259809, 262370, 263299, 266329, 268677, 269819, -270432, -271485, 276236,
    277409, 279403, 282963, 284415, 289683, 290674, 295815, 298180, -298358, 299812,
    303488, 303610, -305175, 306084, 309475, 312002, 313813, 313934, 314405, 314536,
    317559, 318532, -320442, 320930, 322952, 323845, 324409, 324530, 326351, 331938,
    333616, 333953, 335689, 336139, 336174, 340939, 341323, 344018, 344901, 345501,
    345638, -346871, 349905, -350690, 350988, 356184, 356475, 357134, 357249, 358367,
    360465, 361505, -361590, 363022, 364484, 371651, 372426, 372793, 373917, 374403,
    375144, -377436, 377561, 380688, 385583, 387800, 388215, 388344, 393713, 394494,
    395113, -397549, 399185, 400039, 404141, 406780, 407296, 408597, 412040, 412609,
    413658, 415208, 416482, -419972, 421336, 422702, 423325, 423562, 426529, 427963,
    430333, 432008, 436589, 440277, 440526, 444471, 445103, -449454, 450451, 451983,
    452281, 453436, 454672, 456730, 456985, 457746, 457872, 458530, 462023, 465870,
    466910, 469519, 470570, 476715, 479354, 480066, 482319, -485134, 485789, 487899,
    489789, 490551, 491676, 493156, 496822, 498543, 498693, 499973, 501539, 502386,
    503153, 505274, 506297, 510128, 510647, 510769, 510862, 510972, 511885, 512392,
    513181, 513302, 514319, 515370, 515483, 517748, 518006, 519419, 521217, 521434,
    -523853, 524766, 526623, 528015, 528874, 529929, 532196, 533024, 533326, 534621,
    535648, 536058, 536453, 539855, 541066, -542379, 547871, 549238, 551359, 551651,
    553658, 555983, 557264, 559687, 562939, 564238, 564431, 565492, 565613, 567563,
    -568038, 570719, 570932, 572004, 572190, 572284, 572422, 573838, 574294, 575075,
    577304, 577980, 580474, 580936, 582612, 582731, 583314, 586259, 587224, 590737,
    590857, 591465, 592777, 592892, 593377, 593803, 594984, 597859, 599276, 602795,
    604421, 604929, 608053, 608274, 608895, -610015, 612267, 612986, 613116, 613768,
    614503, 615017, -617300, 620376, 622909, 623013, 623131, 623806, 624020, 624255,
    625325, 626775, 630106, 631466, 633387, 636426, 642033, 642356, -642746, 645306,
    648404, 654491, 656366, 658309, 660355, 662988, -664452, 665367, 667451, 669012,
    670570, 675482, -678029, 678168, 678950, 681348, 682255, 683112, 684315, 688645,
    690125, 692041, 692299, 694298, -696135, 697983, 698145, 698303, 700398, -700483,
    702034, 703807, 704825, 705371, 714013, 714254, 716749, 716967, 717404, 718956,
    720590, 725240, 725961, 727287, 728574, 729984, 730101, -734196, -736247, 738397,
    739116, 739388, 740347, 741157, -742120, 743912, 744667, -744823, 746583, 748094,
    750382, 751881, 754622, 755763, 759902, 760719, 761003, -761100, 764367, 765229,
    765576, 767156, 767698, 768391, 768896, 769723, 770026, 773285, 773411, 773774,
    777789, 777898, 778551, 778673, 779746, 781063, 786288, 787025, 788364, -790421,
    792954, 794251, 794373, 794873, 795519, 795849, 796322, 796904, 797809, 797868,
    799557, 802669, 804852, 805813, 806733, 808562, 809411, 809537, 811725, 812122,
    812614, 812728, 813176, 814580, 814882, 816741, 818210, 819748, 820381, 820757,
    822150, -825691, 828727, 829100, 833364, 833504, 840146, 841287, 843258, 844450,
    846403, 847618, -850660, 851717, 855141, 856333, 857551, 859132, 859931, 861358,
    861657, 861798, 862040, 862776, 865666, 866091, 866212, 867342, 867631, 870342,
    871974, 872857, 873162, 874317, 874427, 874821, 876672, -877384, 878398, 880685,
    882035, 882708, 884015, 885026, 885812, 889033, 891151, 893603, 900968, 904683,
    906542, 906877, 907373, -907466, 908235, 911457, 912382, 914887, 920895, 922048,
    922789, 923472, 923588, -924383, 926599, 929555, 929883, 931091, -931262, 931575,
    932250, 933541, 936223, -938117, 939404, 942997, 946233, 948500, -949383, 950416,
    950841, 952038, 956529, -958302, 963391, 965279, 967347, 967965, 970512, -972296,
    972940, 973297, 973475, 975613, -976651, 976767, 979089, 981751, 982472, -984425,
    986365, 986467, 986587, 987064, 987644, 989792, 989907, 990863, 993003, 993196,
    994455, 995080, 1001607, 1001743, 1001865, 1004681, 1007992, 1008030, 1008583, 1012957,
    1013210, 1014864, 1015029, 1015239, 1017449, 1020521, 1021076, 1022572, 1023133, 1024486,
    1026094, 1026998, 1027640, 1032167, -1042199, -1042910, 1044757, 1045439, 1047557, 1049110,
    1052965, -1054855, 1060433, 1061990, 1067162, 1067658, 1068133, 1070987, 1071163, 1074537,
    1077073, 1077650, 1078256, 1087559, 1088203, 1091474, 1093083, 1094789, 1095114, 1096797,
    -1097448, 1101328, 1102501, 1109441, 1109557, 1112241, 1113273, 1113358, -1113514, 1114279,
    1120206, 1120542, 1121271, 1124241, 1125092, 1125406, 1126326, 1126773, -1129861, 1130321,
    1130562, 1131020, 1134635, 1135372, 1135527, 1136601, 1136725, 1138460, 1141339, 1141656,
    1143266, 1143635, 1144507, 1144617, 1147038, 1147259, 1149798, 1150896, 1152020, 1152787,
    1154688, 1156373, 1158271, 1159105, 1159880, 1161234, 1161361, 1164846, -1166480, 1167509,
    1171135, 1172214, 1176696, 1178444, 1185064, 1185176, 1189131, 1189869, 1190250, 1193212,
    1197259, 1198877, 1199506, 1201905, 1204646, 1205164, 1207266, 1207388, 1208075, 1208290,
    1209804, 1212661, 1213339, 1213460, 1214715, 1215335, 1215449, 1217961, 1218278, 1220912,
    1226125, 1226416, 1226546, 1230503, 1231616, 1231772, 1232981, 1234372, 1236737, 1237120,
    1237398, 1237856, 1241114, 1241675, 1243272, 1247876, 1249899, 1251525, 1251764, 1252842,
    1254845, -1255320, 1256144, 1259748, 1262525, 1265837, 1268226, 1268653, 1270103, 1270419,
    1271000, 1272094, 1272931, 1274146, 1275760, 1276295, 1276535, 1281261, 1283965, 1285303,
    1287047, -1287321, 1287839, 1288536, 1297080, 1300393, 1305057, 1305545, 1306004, 1306464,
    1307239, 1308789, 1309090, 1311387, 1312928, 1313040, 1318626, 1321444, 1324854, 1332705,
    1335448, -1336760, 1338065, 1341456, 1345868, 1346028, 1346241, 1346649, 1347356, 1350923,
    1351760, 1352413, 1356062, 1356418, 1359397, 1359739, 1361296, 1362316, 1362523, 1363911,
    1365345, 1367804, 1368008, 1368383, 1369067, 1372405, 1375896, 1376803, 1379005, 1379422,
    1380475, 1380597, 1383852, 1385460, 1385707, -1385867, 1386338, 1387528, 1387641, 1396337,
    1396550, 1396857, 1398064, 1398622, 1399476, 1402019, 1404947, -1405067, 1407143, 1407266,
    1408597, 1409511, 1411575, 1413586, 1413869, 1414797, 1415357, 1418594, 1419691, 1420083,
    1426232, 1426354, 1428058, 1429993, 1430138, -1431942, -1432661, 1435434, 1435829, 1436727,
    1437910, 1439053, 1439708, 1439743, 1440788, 1440931, 1441570, 1443207, -1443431, 1444307,
    1446505, 1447734, 1448046, 1450900, 1452268, 1454587, 1454930, 1458074, 1458194, 1459325,
    1462678, 1464005, 1464154, 1464480, -1468687, 1470712, 1472430, 1472793, 1474949, 1477022,
};

int main(void)
{
    zcash_hashrate_t * h = calloc(1, sizeof(*h));
    assert(h != NULL);
    zcash_hashrate_values_t v;
    zcash_hashrate_get(h, 10 * S, &v);
    near(v.pool, 0);
    near(v.pool_1h, 0);

    uint8_t target[32];
    assert(zcash_stratum_parse_target_hex(
        "0008000000000000000000000000000000000000000000000000000000000000", target));
    near(zcash_hashrate_target_difficulty(target), 1);
    target_for(0.25, target);
    near(zcash_hashrate_target_difficulty(target), 0.25);
    memset(target, 0, sizeof(target));
    near(zcash_hashrate_target_difficulty(target), 0);
    near(zcash_hashrate_target_difficulty(NULL), 0);

    /* One difficulty-1 share is 8192 expected Equihash solutions. */
    int64_t start = 20 * S;
    zcash_hashrate_start(h, start);
    zcash_hashrate_submit(h, 3, 1);
    zcash_hashrate_response(h, 3, true, start + S);
    zcash_hashrate_response(h, 3, true, start + S); /* duplicate response */
    zcash_hashrate_get(h, start + 2 * S, &v);
    near(v.pool_1m, 4096);

    /* Rejected and unknown responses do not contribute. */
    zcash_hashrate_submit(h, 4, 10);
    zcash_hashrate_response(h, 4, false, start + 2 * S);
    zcash_hashrate_response(h, 99, true, start + 2 * S);
    zcash_hashrate_get(h, start + 2 * S, &v);
    near(v.pool_1m, 4096);

    /* Delayed acceptance keeps the difficulty at submission time. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_submit(h, 5, 8);
    zcash_hashrate_submit(h, 6, 16);
    zcash_hashrate_response(h, 6, true, 5 * S);
    zcash_hashrate_response(h, 5, true, 6 * S);
    zcash_hashrate_get(h, 12 * S, &v);
    near(v.pool, (8.0 + 16.0) * 8192.0 / 12.0);

    /* Pool reconnect discards unanswered shares but retains history. */
    zcash_hashrate_submit(h, 7, 16);
    zcash_hashrate_clear_pending(h);
    zcash_hashrate_response(h, 7, true, 12 * S);
    zcash_hashrate_get(h, 12 * S, &v);
    near(v.pool, (8.0 + 16.0) * 8192.0 / 12.0);

    /* Synthetic 54 kSol/s, within stock 52-56 kSol/s at 880 mV / 850 MHz. */
    clear(h);
    zcash_hashrate_start(h, 0);
    target_for(54000.0 / 8192.0, target);
    double difficulty = zcash_hashrate_target_difficulty(target);
    for (int sec = 0; sec < 3600; sec++) {
        zcash_hashrate_submit(h, (uint32_t)sec + 3, difficulty);
        zcash_hashrate_response(h, (uint32_t)sec + 3, true, (int64_t)sec * S);
    }
    zcash_hashrate_get(h, 3599 * S + 999999, &v);
    near(v.pool_1m, 54000);
    near(v.pool_10m, 54000);
    near(v.pool_1h, 54000);
    printf("Pool-credited cross-check: 1m %.3f, 10m %.3f, 1h %.3f kSol/s\n",
           v.pool_1m / 1000.0, v.pool_10m / 1000.0, v.pool_1h / 1000.0);

    /* Halving pool difficulty halves the work represented by each share. */
    clear(h);
    zcash_hashrate_start(h, 0);
    for (int sec = 0; sec < 600; sec++) {
        double d = sec < 540 ? 8.0 : 4.0;
        zcash_hashrate_submit(h, (uint32_t)sec + 3, d);
        zcash_hashrate_response(h, (uint32_t)sec + 3, true, (int64_t)sec * S);
    }
    zcash_hashrate_get(h, 600 * S, &v);
    /* Bucket window at second 600 is seconds 541..600. */
    near(v.pool_1m, 59.0 * 4.0 * 8192.0 / 60.0);
    near(v.pool_10m, (539.0 * 8.0 + 60.0 * 4.0) * 8192.0 / 600.0);

    /* Expire each rolling window and reuse ring buckets. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_submit(h, 3, 8);
    zcash_hashrate_response(h, 3, true, 0);
    zcash_hashrate_get(h, 59 * S, &v);
    near(v.pool_1m, 8.0 * 8192.0 / 59.0);
    zcash_hashrate_get(h, 60 * S, &v);
    near(v.pool_1m, 0);
    near(v.pool_10m, 8.0 * 8192.0 / 60.0);
    zcash_hashrate_get(h, 600 * S, &v);
    near(v.pool_10m, 0);
    near(v.pool_1h, 8.0 * 8192.0 / 600.0);
    zcash_hashrate_get(h, 3600 * S, &v);
    near(v.pool_1h, 0);

    zcash_hashrate_submit(h, 4, 16);
    zcash_hashrate_response(h, 4, true, 3600 * S);
    zcash_hashrate_get(h, 3600 * S, &v);
    near(v.pool_1m, 16.0 * 8192.0 / 60.0);
    near(v.pool_10m, 16.0 * 8192.0 / 600.0);
    near(v.pool_1h, 16.0 * 8192.0 / 3600.0);

    /* A full pending table remains bounded and keeps the newest shares. */
    clear(h);
    zcash_hashrate_start(h, 0);
    for (uint32_t i = 3; i < 3 + ZCASH_HR_PENDING + 1; i++) {
        zcash_hashrate_submit(h, i, 8);
    }
    zcash_hashrate_response(h, 3, true, S);
    zcash_hashrate_get(h, S, &v);
    near(v.pool, 0);
    zcash_hashrate_response(h, 3 + ZCASH_HR_PENDING, true, S);
    zcash_hashrate_get(h, S, &v);
    near(v.pool, 8.0 * 8192.0);

    /* Dashboard statistics: only verified solutions set the best difficulty. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_solution(h, true, 0.75, S);
    zcash_hashrate_solution(h, false, 1000, 2 * S);
    zcash_hashrate_solution(h, true, 12.5, 3 * S);
    zcash_hashrate_solution(h, true, 3, 4 * S);
    zcash_hashrate_submit(h, 3, 8);
    zcash_hashrate_response(h, 3, true, 4 * S);
    zcash_hashrate_get(h, 5 * S, &v);
    near(v.error_percentage, 25);
    near(v.best_difficulty, 12.5);
    near(v.total_solutions, 3 * 8 * 8192);
    zcash_hashrate_get(h, 100 * S, &v);
    near(v.error_percentage, 0);
    near(v.total_solutions, 3 * 8 * 8192);

    /* Stock: 99 chip results in 120 seconds. */
    clear(h);
    zcash_hashrate_start(h, 0);
    for (int i = 0; i < 99; i++) {
        int64_t t = (int64_t)(i + 1) * 120 * S / 100;
        zcash_hashrate_solution(h, true, 8.0, t);
    }
    zcash_hashrate_get(h, 120 * S, &v);
    near(ZCASH_SOLUTIONS_PER_CHIP_RESULT, 65536);
    near(v.current, 99.0 * 8.0 * 8192.0 / 120.0);
    assert(fabs(v.current / 1000.0 - 54.0672) < 0.001);
    near(v.rate_1h, v.current);
    near(v.pool, 0);
    printf("Stock: 99 verified in 120 s = %.3f kSol/s\n", v.current / 1000.0);

    /* Replay 877 verified and 63 invalid results from 1481.6 seconds at 850 mV / 800 MHz. */
    clear(h);
    zcash_hashrate_start(h, 0);
    const double vardiff[] = {0.01, 0.02, 0.04, 0.07, 0.1, 0.2, 0.3, 0.7, 1.0, 2.0, 4.0, 7.0, 13.0};
    unsigned valid_count = 0, invalid_count = 0;
    for (unsigned i = 0; i < sizeof(recorded_run) / sizeof(recorded_run[0]); i++) {
        int32_t e = recorded_run[i];
        bool valid = e > 0;
        int64_t t = (int64_t)((valid ? e : -e) - 1) * 1000;
        unsigned step = valid_count / 72;
        if (step >= sizeof(vardiff) / sizeof(vardiff[0])) step = sizeof(vardiff) / sizeof(vardiff[0]) - 1;
        zcash_hashrate_solution(h, valid, valid ? 8.0 : 0.0, t);
        if (!valid) {
            invalid_count++;
            continue;
        }
        valid_count++;
        zcash_hashrate_values_t before, after;
        zcash_hashrate_get(h, t, &before);
        zcash_hashrate_submit(h, valid_count, vardiff[step]);
        if (valid_count % 72 == 0) {
            /* A difficulty change or reconnect must retain chip history. */
            zcash_hashrate_clear_pending(h);
            zcash_hashrate_start(h, t);
        } else {
            zcash_hashrate_response(h, valid_count, true, t);
        }
        zcash_hashrate_get(h, t, &after);
        near(after.current, before.current);
        near(after.rate_1m, before.rate_1m);
        near(after.rate_10m, before.rate_10m);
        near(after.rate_1h, before.rate_1h);
        near(after.total_solutions, before.total_solutions);
    }
    assert(valid_count == 877);
    assert(invalid_count == 63);
    zcash_hashrate_get(h, 1481600000LL, &v);
    near(v.rate_1h, 877.0 * 8.0 * 8192.0 / 1481.6);
    assert(fabs(v.rate_1h / 1000.0 - 38.792570) < 0.001);
    near(v.current, 335.0 * 8.0 * 8192.0 / 600.0);
    near(v.current, v.rate_10m);
    near(v.rate_1m, 36.0 * 8.0 * 8192.0 / 60.0);
    near(v.pool, v.pool_10m);
    near(v.total_solutions, 877.0 * 8.0 * 8192.0);
    assert(v.pool > 0.0 && fabs(v.pool - v.current) > 1.0);
    printf("926e0b4: 877 verified in 1481.6 s = %.3f kSol/s; final 10m %.3f kSol/s\n",
           v.rate_1h / 1000.0, v.current / 1000.0);

    /* Valid chip results count even when the pool credits none of them. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_solution(h, true, 8.0, 0);
    zcash_hashrate_solution(h, false, 0.0, 0);
    zcash_hashrate_get(h, 59 * S, &v);
    near(v.rate_1m, 65536.0 / 59.0);
    near(v.current, 65536.0 / 59.0);
    near(v.pool, 0);
    zcash_hashrate_get(h, 60 * S, &v);
    near(v.rate_1m, 0);
    near(v.rate_10m, 65536.0 / 60.0);
    zcash_hashrate_get(h, 599 * S, &v);
    near(v.current, 65536.0 / 599.0);
    zcash_hashrate_get(h, 600 * S, &v);
    near(v.current, 0);
    near(v.rate_1h, 65536.0 / 600.0);
    zcash_hashrate_get(h, 3600 * S, &v);
    near(v.rate_1h, 0);
    zcash_hashrate_solution(h, true, 13.0, 3600 * S);
    zcash_hashrate_get(h, 3600 * S, &v);
    near(v.rate_1m, 65536.0 / 60.0);
    near(v.current, 65536.0 / 600.0);
    near(v.rate_1h, 65536.0 / 3600.0);
    near(v.total_solutions, 2.0 * 65536.0);

    near(zcash_expected_hashrate(850), 55600);
    near(zcash_expected_hashrate(800), 55600.0 * 800.0 / 850.0);
    near(zcash_expected_hashrate(0), 0);
    near(zcash_expected_hashrate(NAN), 0);
    near(zcash_expected_hashrate(-1), 0);
    near(zcash_efficiency_j_per_ksol(140, 850, 164400, 38792.57), 140.0 / 38.79257);
    near(zcash_efficiency_j_per_ksol(0, 882, 178600, 50244.363), 0.882 * 178.6 / 50.244363);
    near(zcash_efficiency_j_per_ksol(NAN, 882, 178600, 50244.363), 0.882 * 178.6 / 50.244363);
    near(zcash_efficiency_j_per_ksol(140, 850, 164400, 0), 0);
    near(zcash_efficiency_j_per_ksol(0, 0, 0, 38792.57), 0);

    free(h);
    puts("Zcash hashrate tests passed");
    return 0;
}

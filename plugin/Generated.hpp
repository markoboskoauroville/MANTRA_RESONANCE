#pragma once
namespace mr { namespace gen {
inline constexpr double THETA_BASE[] = {3.3, 18.0, 50.0, 0.3, 40.0, 0.02, 400.0, 0.6, 60.0, 0.05, 3.2, 2000.0, 4.0, 14000.0, 0.6, 0.02, 0.06, 0.2};
inline constexpr int DETAIL_N = 3;
inline constexpr double DETAIL_X[] = {0.0, 5.0, 10.0};
inline constexpr double DETAIL_LN_BN[] = {0.0, 0.0, 0.0};
inline constexpr double DETAIL_LN_BW[] = {0.0, 0.0, 0.0};
inline constexpr double DETAIL_LN_BP[] = {1.75, 0.0, -1.75};
inline constexpr double DETAIL_LN_C[] = {-0.9, 0.0, 0.3};
inline constexpr int DEPTH_N = 3;
inline constexpr double DEPTH_X[] = {0.0, 5.0, 10.0};
inline constexpr double DEPTH_C[] = {0.0, 1.0, 2.0};
inline constexpr double DEPTH_R0[] = {0.0, 0.0, 0.0};
inline constexpr double DEPTH_R1[] = {0.0, 0.0, 0.0};
inline constexpr double TIME_DEC = 0.218;
inline constexpr double TILT_DETAIL_EXP = 0.75;
inline constexpr double BAND_PRE_DB = 1.0;
inline constexpr int HARD_N = 3;
inline constexpr double HARD_X[] = {0.0, 5.0, 10.0};
inline constexpr double HARD_T[] = {-10.0, -36.0, -80.0};
inline constexpr double HARD_KNEE = 32.0;
inline constexpr double HARD_RATIO = 0.25;
inline constexpr double HARD_TILT_DB_OCT = 5.5;
inline constexpr double HARD_BAND_NORM = 0.667;
inline constexpr int FREQ_N = 41;
inline constexpr double FREQ_TAB[] = {19.999999999999996, 37.41690142595793, 62.00336582468542, 90.25326290412828, 121.55315073573368, 156.6983000888179, 196.10011685493873, 240.3691876261434, 290.25112387334326, 346.39952281050756, 409.53611083498896, 480.59179414725287, 560.6290526594703, 650.8770217329013, 752.7231557779196, 865.4368941368557, 986.8115796139842, 1124.5665724920393, 1292.5532964024185, 1486.419634684529, 1692.9823778569255, 1921.4427769437918, 2187.4208241350016, 2486.661411823939, 2815.9638961018263, 3187.6205390336904, 3614.5179815952997, 4108.971712436064, 4674.175209982986, 5297.785793486472, 5976.560946350159, 6732.752606886, 7598.99392180658, 8591.123631534936, 9694.197466123303, 10890.546092562363, 12260.378554801222, 13936.85863624448, 15872.974965704212, 17898.71711251111, 19999.99999999998};
} }

/* DVR-2: the Reverb 4000's EMT250-style generic reverb, algorithm 7.
 *
 * The front end filters the block and rotates it into the wet path; the wet
 * engine decimates, interpolates and drives a tank that runs the modulation,
 * the early reflection network, the four diffusion lanes and the delay taps.
 * The tail mixes the wet return with the dry block and publishes the peak and
 * modulation status words. The section order below follows one eight frame
 * block through P:0x02f1..P:0x0ab7; X:0x180000 and above is the arena.
 */
#include "r4k_dvr2_internal.h"

#include "r4k_dsp_math.h"
#include "r4k_input_dc.h"
#include "r4k_job.h"
#include "r4k_process.h"
#include "r4k_tables.h"

#include <stddef.h>
#include <string.h>

const int32_t r4k_dvr2_ramp_table[R4K_DVR2_RAMP_WORDS] = {
    0xffffff, 0xfffffd, 0xfffffa, 0xfffff8, 0xfffff5, 0xfffff3, 0xfffff0, 0xffffee, 0xffffeb,
    0xffffe9, 0xffffe6, 0xffffe4, 0xffffe1, 0xffffdf, 0xffffdc, 0xffffda, 0xffffd7, 0xffffd5,
    0xffffd3, 0xffffd0, 0xffffce, 0xffffcb, 0xffffc9, 0xffffc6, 0xffffc4, 0xffffc1, 0xffffbf,
    0xffffbc, 0xffffba, 0xffffb7, 0xffffb5, 0xffffb2, 0xffffb0, 0xffffad, 0xffffab, 0xffffa8,
    0xffffa6, 0xffffa3, 0xffffa1, 0xffff9e, 0xffff9c, 0xffff99, 0xffff97, 0xffff94, 0xffff92,
    0xffff8f, 0xffff8d, 0xffff8a, 0xffff88, 0xffff85, 0xffff83, 0xffff81, 0xffff7e, 0xffff7c,
    0xffff79, 0xffff77, 0xffff74, 0xffff72, 0xffff6f, 0xffff6d, 0xffff6a, 0xffff68, 0xffff65,
    0xffff63, 0xffff60, 0xffff5e, 0xffff5b, 0xffff59, 0xffff56, 0xffff54, 0xffff51, 0xffff4f,
    0xffff4c, 0xffff4a, 0xffff47, 0xffff45, 0xffff42, 0xffff40, 0xffff3d, 0xffff3b, 0xffff38,
    0xffff36, 0xffff33, 0xffff31, 0xffff2e, 0xffff2c, 0xffff29, 0xffff27, 0xffff24, 0xffff22,
    0xffff1f, 0xffff1d, 0xffff1a, 0xffff18, 0xffff15, 0xffff13, 0xffff10, 0xffff0e, 0xffff0b,
    0xffff09, 0xffff06, 0xffff04, 0xffff01, 0xfffeff, 0xfffefc, 0xfffefa, 0xfffef7, 0xfffef5,
    0xfffef2, 0xfffef0, 0xfffeed, 0xfffeeb, 0xfffee8, 0xfffee6, 0xfffee3, 0xfffee1, 0xfffede,
    0xfffedc, 0xfffed9, 0xfffed7, 0xfffed4, 0xfffed2, 0xfffecf, 0xfffecd, 0xfffeca, 0xfffec8,
    0xfffec5, 0xfffec3, 0xfffec0, 0xfffebe, 0xfffebb, 0xfffeb9, 0xfffeb6, 0xfffeb4, 0xfffeb1,
    0xfffeaf, 0xfffeac, 0xfffeaa, 0xfffea7, 0xfffea5, 0xfffea2, 0xfffea0, 0xfffe9d, 0xfffe9b,
    0xfffe98, 0xfffe96, 0xfffe93, 0xfffe91, 0xfffe8e, 0xfffe8c, 0xfffe89, 0xfffe87, 0xfffe84,
    0xfffe82, 0xfffe7f, 0xfffe7d, 0xfffe7a, 0xfffe78, 0xfffe75, 0xfffe72, 0xfffe70, 0xfffe6d,
    0xfffe6b, 0xfffe68, 0xfffe66, 0xfffe63, 0xfffe61, 0xfffe5e, 0xfffe5c, 0xfffe59, 0xfffe57,
    0xfffe54, 0xfffe52, 0xfffe4f, 0xfffe4d, 0xfffe4a, 0xfffe48, 0xfffe45, 0xfffe43, 0xfffe40,
    0xfffe3d, 0xfffe3b, 0xfffe38, 0xfffe36, 0xfffe33, 0xfffe31, 0xfffe2e, 0xfffe2c, 0xfffe29,
    0xfffe27, 0xfffe24, 0xfffe22, 0xfffe1f, 0xfffe1d, 0xfffe1a, 0xfffe17, 0xfffe15, 0xfffe12,
    0xfffe10, 0xfffe0d, 0xfffe0b, 0xfffe08, 0xfffe06, 0xfffe03, 0xfffe01, 0xfffdfe, 0xfffdfb,
    0xfffdf9, 0xfffdf6, 0xfffdf4, 0xfffdf1, 0xfffdef, 0xfffdec, 0xfffdea, 0xfffde7, 0xfffde5,
    0xfffde2, 0xfffddf, 0xfffddd, 0xfffdda, 0xfffdd8, 0xfffdd5, 0xfffdd3, 0xfffdd0, 0xfffdce,
    0xfffdcb, 0xfffdc8, 0xfffdc6, 0xfffdc3, 0xfffdc1, 0xfffdbe, 0xfffdbc, 0xfffdb9, 0xfffdb6,
    0xfffdb4, 0xfffdb1, 0xfffdaf, 0xfffdac, 0xfffdaa, 0xfffda7, 0xfffda5, 0xfffda2, 0xfffd9f,
    0xfffd9d, 0xfffd9a, 0xfffd98, 0xfffd95, 0xfffd93, 0xfffd90, 0xfffd8d, 0xfffd8b, 0xfffd88,
    0xfffd86, 0xfffd83, 0xfffd80, 0xfffd7e, 0xfffd7b, 0xfffd79, 0xfffd76, 0xfffd74, 0xfffd71,
    0xfffd6e, 0xfffd6c, 0xfffd69, 0xfffd67, 0xfffd64, 0xfffd61, 0xfffd5f, 0xfffd5c, 0xfffd5a,
    0xfffd57, 0xfffd55, 0xfffd52, 0xfffd4f, 0xfffd4d, 0xfffd4a, 0xfffd48, 0xfffd45, 0xfffd42,
    0xfffd40, 0xfffd3d, 0xfffd3b, 0xfffd38, 0xfffd35, 0xfffd33, 0xfffd30, 0xfffd2e, 0xfffd2b,
    0xfffd28, 0xfffd26, 0xfffd23, 0xfffd20, 0xfffd1e, 0xfffd1b, 0xfffd19, 0xfffd16, 0xfffd13,
    0xfffd11, 0xfffd0e, 0xfffd0c, 0xfffd09, 0xfffd06, 0xfffd04, 0xfffd01, 0xfffcfe, 0xfffcfc,
    0xfffcf9, 0xfffcf7, 0xfffcf4, 0xfffcf1, 0xfffcef, 0xfffcec, 0xfffce9, 0xfffce7, 0xfffce4,
    0xfffce2, 0xfffcdf, 0xfffcdc, 0xfffcda, 0xfffcd7, 0xfffcd4, 0xfffcd2, 0xfffccf, 0xfffccc,
    0xfffcca, 0xfffcc7, 0xfffcc4, 0xfffcc2, 0xfffcbf, 0xfffcbd, 0xfffcba, 0xfffcb7, 0xfffcb5,
    0xfffcb2, 0xfffcaf, 0xfffcad, 0xfffcaa, 0xfffca7, 0xfffca5, 0xfffca2, 0xfffc9f, 0xfffc9d,
    0xfffc9a, 0xfffc97, 0xfffc95, 0xfffc92, 0xfffc8f, 0xfffc8d, 0xfffc8a, 0xfffc87, 0xfffc85,
    0xfffc82, 0xfffc7f, 0xfffc7d, 0xfffc7a, 0xfffc77, 0xfffc75, 0xfffc72, 0xfffc6f, 0xfffc6d,
    0xfffc6a, 0xfffc67, 0xfffc65, 0xfffc62, 0xfffc5f, 0xfffc5c, 0xfffc5a, 0xfffc57, 0xfffc54,
    0xfffc52, 0xfffc4f, 0xfffc4c, 0xfffc4a, 0xfffc47, 0xfffc44, 0xfffc42, 0xfffc3f, 0xfffc3c,
    0xfffc39, 0xfffc37, 0xfffc34, 0xfffc31, 0xfffc2f, 0xfffc2c, 0xfffc29, 0xfffc26, 0xfffc24,
    0xfffc21, 0xfffc1e, 0xfffc1c, 0xfffc19, 0xfffc16, 0xfffc13, 0xfffc11, 0xfffc0e, 0xfffc0b,
    0xfffc09, 0xfffc06, 0xfffc03, 0xfffc00, 0xfffbfe, 0xfffbfb, 0xfffbf8, 0xfffbf5, 0xfffbf3,
    0xfffbf0, 0xfffbed, 0xfffbea, 0xfffbe8, 0xfffbe5, 0xfffbe2, 0xfffbdf, 0xfffbdd, 0xfffbda,
    0xfffbd7, 0xfffbd4, 0xfffbd2, 0xfffbcf, 0xfffbcc, 0xfffbc9, 0xfffbc7, 0xfffbc4, 0xfffbc1,
    0xfffbbe, 0xfffbbc, 0xfffbb9, 0xfffbb6, 0xfffbb3, 0xfffbb1, 0xfffbae, 0xfffbab, 0xfffba8,
    0xfffba5, 0xfffba3, 0xfffba0, 0xfffb9d, 0xfffb9a, 0xfffb98, 0xfffb95, 0xfffb92, 0xfffb8f,
    0xfffb8c, 0xfffb8a, 0xfffb87, 0xfffb84, 0xfffb81, 0xfffb7e, 0xfffb7c, 0xfffb79, 0xfffb76,
    0xfffb73, 0xfffb70, 0xfffb6e, 0xfffb6b, 0xfffb68, 0xfffb65, 0xfffb62, 0xfffb60, 0xfffb5d,
    0xfffb5a, 0xfffb57, 0xfffb54, 0xfffb51, 0xfffb4f, 0xfffb4c, 0xfffb49, 0xfffb46, 0xfffb43,
    0xfffb40, 0xfffb3e, 0xfffb3b, 0xfffb38, 0xfffb35, 0xfffb32, 0xfffb2f, 0xfffb2d, 0xfffb2a,
    0xfffb27, 0xfffb24, 0xfffb21, 0xfffb1e, 0xfffb1b, 0xfffb19, 0xfffb16, 0xfffb13, 0xfffb10,
    0xfffb0d, 0xfffb0a, 0xfffb07, 0xfffb05, 0xfffb02, 0xfffaff, 0xfffafc, 0xfffaf9, 0xfffaf6,
    0xfffaf3, 0xfffaf0, 0xfffaee, 0xfffaeb, 0xfffae8, 0xfffae5, 0xfffae2, 0xfffadf, 0xfffadc,
    0xfffad9, 0xfffad6, 0xfffad4, 0xfffad1, 0xffface, 0xfffacb, 0xfffac8, 0xfffac5, 0xfffac2,
    0xfffabf, 0xfffabc, 0xfffab9, 0xfffab6, 0xfffab4, 0xfffab1, 0xfffaae, 0xfffaab, 0xfffaa8,
    0xfffaa5, 0xfffaa2, 0xfffa9f, 0xfffa9c, 0xfffa99, 0xfffa96, 0xfffa93, 0xfffa90, 0xfffa8d,
    0xfffa8a, 0xfffa87, 0xfffa85, 0xfffa82, 0xfffa7f, 0xfffa7c, 0xfffa79, 0xfffa76, 0xfffa73,
    0xfffa70, 0xfffa6d, 0xfffa6a, 0xfffa67, 0xfffa64, 0xfffa61, 0xfffa5e, 0xfffa5b, 0xfffa58,
    0xfffa55, 0xfffa52, 0xfffa4f, 0xfffa4c, 0xfffa49, 0xfffa46, 0xfffa43, 0xfffa40, 0xfffa3d,
    0xfffa3a, 0xfffa37, 0xfffa34, 0xfffa31, 0xfffa2e, 0xfffa2b, 0xfffa28, 0xfffa25, 0xfffa22,
    0xfffa1f, 0xfffa1c, 0xfffa19, 0xfffa16, 0xfffa13, 0xfffa10, 0xfffa0d, 0xfffa0a, 0xfffa07,
    0xfffa04, 0xfffa01, 0xfff9fe, 0xfff9fb, 0xfff9f8, 0xfff9f5, 0xfff9f1, 0xfff9ee, 0xfff9eb,
    0xfff9e8, 0xfff9e5, 0xfff9e2, 0xfff9df, 0xfff9dc, 0xfff9d9, 0xfff9d6, 0xfff9d3, 0xfff9d0,
    0xfff9cd, 0xfff9ca, 0xfff9c6, 0xfff9c3, 0xfff9c0, 0xfff9bd, 0xfff9ba, 0xfff9b7, 0xfff9b4,
    0xfff9b1, 0xfff9ae, 0xfff9ab, 0xfff9a7, 0xfff9a4, 0xfff9a1, 0xfff99e, 0xfff99b, 0xfff998,
    0xfff995, 0xfff992, 0xfff98e, 0xfff98b, 0xfff988, 0xfff985, 0xfff982, 0xfff97f, 0xfff97c,
    0xfff979, 0xfff975, 0xfff972, 0xfff96f, 0xfff96c, 0xfff969, 0xfff966, 0xfff962, 0xfff95f,
    0xfff95c, 0xfff959, 0xfff956, 0xfff953, 0xfff94f, 0xfff94c, 0xfff949, 0xfff946, 0xfff943,
    0xfff93f, 0xfff93c, 0xfff939, 0xfff936, 0xfff933, 0xfff92f, 0xfff92c, 0xfff929, 0xfff926,
    0xfff923, 0xfff91f, 0xfff91c, 0xfff919, 0xfff916, 0xfff912, 0xfff90f, 0xfff90c, 0xfff909,
    0xfff906, 0xfff902, 0xfff8ff, 0xfff8fc, 0xfff8f9, 0xfff8f5, 0xfff8f2, 0xfff8ef, 0xfff8ec,
    0xfff8e8, 0xfff8e5, 0xfff8e2, 0xfff8de, 0xfff8db, 0xfff8d8, 0xfff8d5, 0xfff8d1, 0xfff8ce,
    0xfff8cb, 0xfff8c7, 0xfff8c4, 0xfff8c1, 0xfff8be, 0xfff8ba, 0xfff8b7, 0xfff8b4, 0xfff8b0,
    0xfff8ad, 0xfff8aa, 0xfff8a6, 0xfff8a3, 0xfff8a0, 0xfff89c, 0xfff899, 0xfff896, 0xfff892,
    0xfff88f, 0xfff88c, 0xfff888, 0xfff885, 0xfff882, 0xfff87e, 0xfff87b, 0xfff877, 0xfff874,
    0xfff871, 0xfff86d, 0xfff86a, 0xfff867, 0xfff863, 0xfff860, 0xfff85c, 0xfff859, 0xfff856,
    0xfff852, 0xfff84f, 0xfff84b, 0xfff848, 0xfff845, 0xfff841, 0xfff83e, 0xfff83a, 0xfff837,
    0xfff833, 0xfff830, 0xfff82d, 0xfff829, 0xfff826, 0xfff822, 0xfff81f, 0xfff81b, 0xfff818,
    0xfff814, 0xfff811, 0xfff80e, 0xfff80a, 0xfff807, 0xfff803, 0xfff800, 0xfff7fc, 0xfff7f9,
    0xfff7f5, 0xfff7f2, 0xfff7ee, 0xfff7eb, 0xfff7e7, 0xfff7e4, 0xfff7e0, 0xfff7dd, 0xfff7d9,
    0xfff7d6, 0xfff7d2, 0xfff7cf, 0xfff7cb, 0xfff7c7, 0xfff7c4, 0xfff7c0, 0xfff7bd, 0xfff7b9,
    0xfff7b6, 0xfff7b2, 0xfff7af, 0xfff7ab, 0xfff7a7, 0xfff7a4, 0xfff7a0, 0xfff79d, 0xfff799,
    0xfff796, 0xfff792, 0xfff78e, 0xfff78b, 0xfff787, 0xfff784, 0xfff780, 0xfff77c, 0xfff779,
    0xfff775, 0xfff772, 0xfff76e, 0xfff76a, 0xfff767, 0xfff763, 0xfff75f, 0xfff75c, 0xfff758,
    0xfff754, 0xfff751, 0xfff74d, 0xfff749, 0xfff746, 0xfff742, 0xfff73e, 0xfff73b, 0xfff737,
    0xfff733, 0xfff730, 0xfff72c, 0xfff728, 0xfff725, 0xfff721, 0xfff71d, 0xfff719, 0xfff716,
    0xfff712, 0xfff70e, 0xfff70a, 0xfff707, 0xfff703, 0xfff6ff, 0xfff6fc, 0xfff6f8, 0xfff6f4,
    0xfff6f0, 0xfff6ec, 0xfff6e9, 0xfff6e5, 0xfff6e1, 0xfff6dd, 0xfff6da, 0xfff6d6, 0xfff6d2,
    0xfff6ce, 0xfff6ca, 0xfff6c7, 0xfff6c3, 0xfff6bf, 0xfff6bb, 0xfff6b7, 0xfff6b3, 0xfff6b0,
    0xfff6ac, 0xfff6a8, 0xfff6a4, 0xfff6a0, 0xfff69c, 0xfff699, 0xfff695, 0xfff691, 0xfff68d,
    0xfff689, 0xfff685, 0xfff681, 0xfff67d, 0xfff679, 0xfff676, 0xfff672, 0xfff66e, 0xfff66a,
    0xfff666, 0xfff662, 0xfff65e, 0xfff65a, 0xfff656, 0xfff652, 0xfff64e, 0xfff64a, 0xfff646,
    0xfff642, 0xfff63e, 0xfff63b, 0xfff637, 0xfff633, 0xfff62f, 0xfff62b, 0xfff627, 0xfff623,
    0xfff61f, 0xfff61b, 0xfff617, 0xfff613, 0xfff60f, 0xfff60a, 0xfff606, 0xfff602, 0xfff5fe,
    0xfff5fa, 0xfff5f6, 0xfff5f2, 0xfff5ee, 0xfff5ea, 0xfff5e6, 0xfff5e2, 0xfff5de, 0xfff5da,
    0xfff5d6, 0xfff5d2, 0xfff5cd, 0xfff5c9, 0xfff5c5, 0xfff5c1, 0xfff5bd, 0xfff5b9, 0xfff5b5,
    0xfff5b1, 0xfff5ac, 0xfff5a8, 0xfff5a4, 0xfff5a0, 0xfff59c, 0xfff598, 0xfff593, 0xfff58f,
    0xfff58b, 0xfff587, 0xfff583, 0xfff57f, 0xfff57a, 0xfff576, 0xfff572, 0xfff56e, 0xfff569,
    0xfff565, 0xfff561, 0xfff55d, 0xfff558, 0xfff554, 0xfff550, 0xfff54c, 0xfff547, 0xfff543,
    0xfff53f, 0xfff53b, 0xfff536, 0xfff532, 0xfff52e, 0xfff529, 0xfff525, 0xfff521, 0xfff51c,
    0xfff518, 0xfff514, 0xfff50f, 0xfff50b, 0xfff507, 0xfff502, 0xfff4fe, 0xfff4f9, 0xfff4f5,
    0xfff4f1, 0xfff4ec, 0xfff4e8, 0xfff4e3, 0xfff4df, 0xfff4db, 0xfff4d6, 0xfff4d2, 0xfff4cd,
    0xfff4c9, 0xfff4c4, 0xfff4c0, 0xfff4bc, 0xfff4b7, 0xfff4b3, 0xfff4ae, 0xfff4aa, 0xfff4a5,
    0xfff4a1, 0xfff49c, 0xfff498, 0xfff493, 0xfff48f, 0xfff48a, 0xfff486, 0xfff481, 0xfff47c,
    0xfff478, 0xfff473, 0xfff46f, 0xfff46a, 0xfff466, 0xfff461, 0xfff45c, 0xfff458, 0xfff453,
    0xfff44f, 0xfff44a, 0xfff445, 0xfff441, 0xfff43c, 0xfff437, 0xfff433, 0xfff42e, 0xfff429,
    0xfff425, 0xfff420, 0xfff41b, 0xfff417, 0xfff412, 0xfff40d, 0xfff409, 0xfff404, 0xfff3ff,
    0xfff3fa, 0xfff3f6, 0xfff3f1, 0xfff3ec, 0xfff3e7, 0xfff3e3, 0xfff3de, 0xfff3d9, 0xfff3d4,
    0xfff3cf, 0xfff3cb, 0xfff3c6, 0xfff3c1, 0xfff3bc, 0xfff3b7, 0xfff3b3, 0xfff3ae, 0xfff3a9,
    0xfff3a4, 0xfff39f, 0xfff39a, 0xfff395, 0xfff390, 0xfff38c, 0xfff387, 0xfff382, 0xfff37d,
    0xfff378, 0xfff373, 0xfff36e, 0xfff369, 0xfff364, 0xfff35f, 0xfff35a, 0xfff355, 0xfff350,
    0xfff34b, 0xfff346, 0xfff341, 0xfff33c, 0xfff337, 0xfff332, 0xfff32d, 0xfff328, 0xfff323,
    0xfff31e, 0xfff319, 0xfff314, 0xfff30f, 0xfff309, 0xfff304, 0xfff2ff, 0xfff2fa, 0xfff2f5,
    0xfff2f0, 0xfff2eb, 0xfff2e5, 0xfff2e0, 0xfff2db, 0xfff2d6, 0xfff2d1, 0xfff2cc, 0xfff2c6,
    0xfff2c1, 0xfff2bc, 0xfff2b7, 0xfff2b1, 0xfff2ac, 0xfff2a7, 0xfff2a2, 0xfff29c, 0xfff297,
    0xfff292, 0xfff28c, 0xfff287, 0xfff282, 0xfff27d, 0xfff277, 0xfff272, 0xfff26c, 0xfff267,
    0xfff262, 0xfff25c, 0xfff257, 0xfff252, 0xfff24c, 0xfff247, 0xfff241, 0xfff23c, 0xfff236,
    0xfff231, 0xfff22b, 0xfff226, 0xfff221, 0xfff21b, 0xfff216, 0xfff210, 0xfff20b, 0xfff205,
    0xfff1ff, 0xfff1fa, 0xfff1f4, 0xfff1ef, 0xfff1e9, 0xfff1e4, 0xfff1de, 0xfff1d8, 0xfff1d3,
    0xfff1cd, 0xfff1c8, 0xfff1c2, 0xfff1bc, 0xfff1b7, 0xfff1b1, 0xfff1ab, 0xfff1a5, 0xfff1a0,
    0xfff19a, 0xfff194, 0xfff18f, 0xfff189, 0xfff183, 0xfff17d, 0xfff178, 0xfff172, 0xfff16c,
    0xfff166, 0xfff160, 0xfff15b, 0xfff155, 0xfff14f, 0xfff149, 0xfff143, 0xfff13d, 0xfff137,
    0xfff131, 0xfff12c, 0xfff126, 0xfff120, 0xfff11a, 0xfff114, 0xfff10e, 0xfff108, 0xfff102,
    0xfff0fc, 0xfff0f6, 0xfff0f0, 0xfff0ea, 0xfff0e4, 0xfff0de, 0xfff0d8, 0xfff0d2, 0xfff0cb,
    0xfff0c5, 0xfff0bf, 0xfff0b9, 0xfff0b3, 0xfff0ad, 0xfff0a7, 0xfff0a1, 0xfff09a, 0xfff094,
    0xfff08e, 0xfff088, 0xfff082, 0xfff07b, 0xfff075, 0xfff06f, 0xfff069, 0xfff062, 0xfff05c,
    0xfff056, 0xfff04f, 0xfff049, 0xfff043, 0xfff03c, 0xfff036, 0xfff030, 0xfff029, 0xfff023,
    0xfff01c, 0xfff016, 0xfff00f, 0xfff009, 0xfff003, 0xffeffc, 0xffeff6, 0xffefef, 0xffefe9,
    0xffefe2, 0xffefdb, 0xffefd5, 0xffefce, 0xffefc8, 0xffefc1, 0xffefbb, 0xffefb4, 0xffefad,
    0xffefa7, 0xffefa0, 0xffef99, 0xffef93, 0xffef8c, 0xffef85, 0xffef7e, 0xffef78, 0xffef71,
    0xffef6a, 0xffef63, 0xffef5d, 0xffef56, 0xffef4f, 0xffef48, 0xffef41, 0xffef3a, 0xffef33,
    0xffef2d, 0xffef26, 0xffef1f, 0xffef18, 0xffef11, 0xffef0a, 0xffef03, 0xffeefc, 0xffeef5,
    0xffeeee, 0xffeee7, 0xffeee0, 0xffeed9, 0xffeed2, 0xffeecb, 0xffeec3, 0xffeebc, 0xffeeb5,
    0xffeeae, 0xffeea7, 0xffeea0, 0xffee98, 0xffee91, 0xffee8a, 0xffee83, 0xffee7b, 0xffee74,
    0xffee6d, 0xffee66, 0xffee5e, 0xffee57, 0xffee4f, 0xffee48, 0xffee41, 0xffee39, 0xffee32,
    0xffee2a, 0xffee23, 0xffee1b, 0xffee14, 0xffee0c, 0xffee05, 0xffedfd, 0xffedf6, 0xffedee,
    0xffede7, 0xffeddf, 0xffedd7, 0xffedd0, 0xffedc8, 0xffedc1, 0xffedb9, 0xffedb1, 0xffeda9,
    0xffeda2, 0xffed9a, 0xffed92, 0xffed8a, 0xffed82, 0xffed7b, 0xffed73, 0xffed6b, 0xffed63,
    0xffed5b, 0xffed53, 0xffed4b, 0xffed43, 0xffed3b, 0xffed33, 0xffed2b, 0xffed23, 0xffed1b,
    0xffed13, 0xffed0b, 0xffed03, 0xffecfb, 0xffecf3, 0xffeceb, 0xffece2, 0xffecda, 0xffecd2,
    0xffecca, 0xffecc2, 0xffecb9, 0xffecb1, 0xffeca9, 0xffeca0, 0xffec98, 0xffec90, 0xffec87,
    0xffec7f, 0xffec76, 0xffec6e, 0xffec65, 0xffec5d, 0xffec54, 0xffec4c, 0xffec43, 0xffec3b,
    0xffec32, 0xffec29, 0xffec21, 0xffec18, 0xffec10, 0xffec07, 0xffebfe, 0xffebf5, 0xffebed,
    0xffebe4, 0xffebdb, 0xffebd2, 0xffebc9, 0xffebc0, 0xffebb8, 0xffebaf, 0xffeba6, 0xffeb9d,
    0xffeb94, 0xffeb8b, 0xffeb82, 0xffeb79, 0xffeb70, 0xffeb66, 0xffeb5d, 0xffeb54, 0xffeb4b,
    0xffeb42, 0xffeb39, 0xffeb2f, 0xffeb26, 0xffeb1d, 0xffeb14, 0xffeb0a, 0xffeb01, 0xffeaf7,
    0xffeaee, 0xffeae5, 0xffeadb, 0xffead2, 0xffeac8, 0xffeabf, 0xffeab5, 0xffeaac, 0xffeaa2,
    0xffea98, 0xffea8f, 0xffea85, 0xffea7b, 0xffea72, 0xffea68, 0xffea5e, 0xffea54, 0xffea4a,
    0xffea41, 0xffea37, 0xffea2d, 0xffea23, 0xffea19, 0xffea0f, 0xffea05, 0xffe9fb, 0xffe9f1,
    0xffe9e7, 0xffe9dc, 0xffe9d2, 0xffe9c8, 0xffe9be, 0xffe9b4, 0xffe9a9, 0xffe99f, 0xffe995,
    0xffe98b, 0xffe980, 0xffe976, 0xffe96b, 0xffe961, 0xffe956, 0xffe94c, 0xffe941, 0xffe937,
    0xffe92c, 0xffe921, 0xffe917, 0xffe90c, 0xffe901, 0xffe8f7, 0xffe8ec, 0xffe8e1, 0xffe8d6,
    0xffe8cb, 0xffe8c0, 0xffe8b5, 0xffe8aa, 0xffe89f, 0xffe894, 0xffe889, 0xffe87e, 0xffe873,
    0xffe868, 0xffe85d, 0xffe852, 0xffe846, 0xffe83b, 0xffe830, 0xffe824, 0xffe819, 0xffe80e,
    0xffe802, 0xffe7f7, 0xffe7eb, 0xffe7df, 0xffe7d4, 0xffe7c8, 0xffe7bd, 0xffe7b1, 0xffe7a5,
    0xffe799, 0xffe78e, 0xffe782, 0xffe776, 0xffe76a, 0xffe75e, 0xffe752, 0xffe746, 0xffe73a,
    0xffe72e, 0xffe722, 0xffe716, 0xffe709, 0xffe6fd, 0xffe6f1, 0xffe6e5, 0xffe6d8, 0xffe6cc,
    0xffe6bf, 0xffe6b3, 0xffe6a7, 0xffe69a, 0xffe68d, 0xffe681, 0xffe674, 0xffe667, 0xffe65b,
    0xffe64e, 0xffe641, 0xffe634, 0xffe627, 0xffe61a, 0xffe60d, 0xffe600, 0xffe5f3, 0xffe5e6,
    0xffe5d9, 0xffe5cc, 0xffe5bf, 0xffe5b1, 0xffe5a4, 0xffe597, 0xffe589, 0xffe57c, 0xffe56e,
    0xffe561, 0xffe553, 0xffe546, 0xffe538, 0xffe52a, 0xffe51d, 0xffe50f, 0xffe501, 0xffe4f3,
    0xffe4e5, 0xffe4d7, 0xffe4c9, 0xffe4bb, 0xffe4ad, 0xffe49f, 0xffe491, 0xffe482, 0xffe474,
    0xffe466, 0xffe457, 0xffe449, 0xffe43a, 0xffe42c, 0xffe41d, 0xffe40e, 0xffe400, 0xffe3f1,
    0xffe3e2, 0xffe3d3, 0xffe3c4, 0xffe3b5, 0xffe3a6, 0xffe397, 0xffe388, 0xffe379, 0xffe36a,
    0xffe35b, 0xffe34b, 0xffe33c, 0xffe32c, 0xffe31d, 0xffe30d, 0xffe2fe, 0xffe2ee, 0xffe2de,
    0xffe2cf, 0xffe2bf, 0xffe2af, 0xffe29f, 0xffe28f, 0xffe27f, 0xffe26f, 0xffe25f, 0xffe24e,
    0xffe23e, 0xffe22e, 0xffe21d, 0xffe20d, 0xffe1fc, 0xffe1ec, 0xffe1db, 0xffe1cb, 0xffe1ba,
    0xffe1a9, 0xffe198, 0xffe187, 0xffe176, 0xffe165, 0xffe154, 0xffe143, 0xffe131, 0xffe120,
    0xffe10f, 0xffe0fd, 0xffe0ec, 0xffe0da, 0xffe0c8, 0xffe0b7, 0xffe0a5, 0xffe093, 0xffe081,
    0xffe06f, 0xffe05d, 0xffe04b, 0xffe038, 0xffe026, 0xffe014, 0xffe001, 0xffdfef, 0xffdfdc,
    0xffdfca, 0xffdfb7, 0xffdfa4, 0xffdf91, 0xffdf7e, 0xffdf6b, 0xffdf58, 0xffdf45, 0xffdf32,
    0xffdf1e, 0xffdf0b, 0xffdef7, 0xffdee4, 0xffded0, 0xffdebd, 0xffdea9, 0xffde95, 0xffde81,
    0xffde6d, 0xffde59, 0xffde44, 0xffde30, 0xffde1c, 0xffde07, 0xffddf3, 0xffddde, 0xffddc9,
    0xffddb5, 0xffdda0, 0xffdd8b, 0xffdd76, 0xffdd60, 0xffdd4b, 0xffdd36, 0xffdd20, 0xffdd0b,
    0xffdcf5, 0xffdce0, 0xffdcca, 0xffdcb4, 0xffdc9e, 0xffdc88, 0xffdc72, 0xffdc5b, 0xffdc45,
    0xffdc2e, 0xffdc18, 0xffdc01, 0xffdbea, 0xffdbd4, 0xffdbbd, 0xffdba6, 0xffdb8e, 0xffdb77,
    0xffdb60, 0xffdb48, 0xffdb31, 0xffdb19, 0xffdb01, 0xffdae9, 0xffdad1, 0xffdab9, 0xffdaa1,
    0xffda88, 0xffda70, 0xffda57, 0xffda3f, 0xffda26, 0xffda0d, 0xffd9f4, 0xffd9db, 0xffd9c1,
    0xffd9a8, 0xffd98f, 0xffd975, 0xffd95b, 0xffd941, 0xffd927, 0xffd90d, 0xffd8f3, 0xffd8d9,
    0xffd8be, 0xffd8a3, 0xffd889, 0xffd86e, 0xffd853, 0xffd838, 0xffd81c, 0xffd801, 0xffd7e5,
    0xffd7ca, 0xffd7ae, 0xffd792, 0xffd776, 0xffd75a, 0xffd73d, 0xffd721, 0xffd704, 0xffd6e7,
    0xffd6ca, 0xffd6ad, 0xffd690, 0xffd673, 0xffd655, 0xffd638, 0xffd61a, 0xffd5fc, 0xffd5de,
    0xffd5bf, 0xffd5a1, 0xffd582, 0xffd564, 0xffd545, 0xffd526, 0xffd506, 0xffd4e7, 0xffd4c7,
    0xffd4a8, 0xffd488, 0xffd467, 0xffd447, 0xffd427, 0xffd406, 0xffd3e5, 0xffd3c4, 0xffd3a3,
    0xffd382, 0xffd361, 0xffd33f, 0xffd31d, 0xffd2fb, 0xffd2d9, 0xffd2b6, 0xffd294, 0xffd271,
    0xffd24e, 0xffd22b, 0xffd207, 0xffd1e4, 0xffd1c0, 0xffd19c, 0xffd178, 0xffd153, 0xffd12f,
    0xffd10a, 0xffd0e5, 0xffd0bf, 0xffd09a, 0xffd074, 0xffd04e, 0xffd028, 0xffd002, 0xffcfdb,
    0xffcfb5, 0xffcf8d, 0xffcf66, 0xffcf3f, 0xffcf17, 0xffceef, 0xffcec7, 0xffce9e, 0xffce76,
    0xffce4d, 0xffce23, 0xffcdfa, 0xffcdd0, 0xffcda6, 0xffcd7c, 0xffcd52, 0xffcd27, 0xffccfc,
    0xffccd1, 0xffcca5, 0xffcc79, 0xffcc4d, 0xffcc21, 0xffcbf4, 0xffcbc7, 0xffcb9a, 0xffcb6c,
    0xffcb3f, 0xffcb11, 0xffcae2, 0xffcab3, 0xffca84, 0xffca55, 0xffca25, 0xffc9f5, 0xffc9c5,
    0xffc995, 0xffc964, 0xffc932, 0xffc901, 0xffc8cf, 0xffc89d, 0xffc86a, 0xffc837, 0xffc804,
    0xffc7d0, 0xffc79c, 0xffc768, 0xffc733, 0xffc6fe, 0xffc6c9, 0xffc693, 0xffc65d, 0xffc626,
    0xffc5ef, 0xffc5b8, 0xffc580, 0xffc548, 0xffc510, 0xffc4d7, 0xffc49d, 0xffc463, 0xffc429,
    0xffc3ef, 0xffc3b3, 0xffc378, 0xffc33c, 0xffc300, 0xffc2c3, 0xffc286, 0xffc248, 0xffc20a,
    0xffc1cb, 0xffc18c, 0xffc14c, 0xffc10c, 0xffc0cb, 0xffc08a, 0xffc048, 0xffc006, 0xffbfc4,
    0xffbf80, 0xffbf3d, 0xffbef8, 0xffbeb3, 0xffbe6e, 0xffbe28, 0xffbde2, 0xffbd9b, 0xffbd53,
    0xffbd0b, 0xffbcc2, 0xffbc78, 0xffbc2e, 0xffbbe4, 0xffbb99, 0xffbb4d, 0xffbb00, 0xffbab3,
    0xffba65, 0xffba17, 0xffb9c7, 0xffb977, 0xffb927, 0xffb8d6, 0xffb884, 0xffb831, 0xffb7de,
    0xffb789, 0xffb735, 0xffb6df, 0xffb689, 0xffb631, 0xffb5d9, 0xffb581, 0xffb527, 0xffb4cd,
    0xffb471, 0xffb415, 0xffb3b8, 0xffb35a, 0xffb2fc, 0xffb29c, 0xffb23c, 0xffb1da, 0xffb178,
    0xffb114, 0xffb0b0, 0xffb04b, 0xffafe5, 0xffaf7d, 0xffaf15, 0xffaeac, 0xffae42, 0xffadd6,
    0xffad6a, 0xffacfc, 0xffac8d, 0xffac1e, 0xffabad, 0xffab3a, 0xffaac7, 0xffaa52, 0xffa9dd,
    0xffa966, 0xffa8ed, 0xffa874, 0xffa7f9, 0xffa77d, 0xffa6ff, 0xffa680, 0xffa600, 0xffa57e,
    0xffa4fb, 0xffa476, 0xffa3f0, 0xffa368, 0xffa2df, 0xffa254, 0xffa1c8, 0xffa13a, 0xffa0aa,
    0xffa019, 0xff9f86, 0xff9ef1, 0xff9e5b, 0xff9dc2, 0xff9d28, 0xff9c8c, 0xff9bee, 0xff9b4e,
    0xff9aac, 0xff9a08, 0xff9962, 0xff98ba, 0xff9810, 0xff9764, 0xff96b5, 0xff9604, 0xff9551,
    0xff949c, 0xff93e4, 0xff932a, 0xff926d, 0xff91ae, 0xff90ec, 0xff9027, 0xff8f60, 0xff8e96,
    0xff8dc9, 0xff8cf9, 0xff8c26, 0xff8b51, 0xff8a78, 0xff899c, 0xff88bd, 0xff87db, 0xff86f5,
    0xff860c, 0xff851f, 0xff842f, 0xff833b, 0xff8244, 0xff8148, 0xff8049, 0xff7f45, 0xff7e3e,
    0xff7d32, 0xff7c22, 0xff7b0e, 0xff79f5, 0xff78d7, 0xff77b5, 0xff768e, 0xff7562, 0xff7431,
    0xff72fa, 0xff71be, 0xff707d, 0xff6f36, 0xff6de9, 0xff6c96, 0xff6b3c, 0xff69dd, 0xff6877,
    0xff670a, 0xff6597, 0xff641c, 0xff629b, 0xff6111, 0xff5f80, 0xff5de7, 0xff5c46, 0xff5a9d,
    0xff58ea, 0xff572f, 0xff556b, 0xff539d, 0xff51c5, 0xff4fe3, 0xff4df7, 0xff4c00, 0xff49fd,
    0xff47ef, 0xff45d5, 0xff43af, 0xff417c, 0xff3f3c, 0xff3cee, 0xff3a92, 0xff3827, 0xff35ac,
    0xff3322, 0xff3088, 0xff2ddc, 0xff2b1f, 0xff284f, 0xff256c, 0xff2275, 0xff1f69, 0xff1c47,
    0xff190f, 0xff15bf, 0xff1257, 0xff0ed5, 0xff0b38, 0xff077f, 0xff03a9, 0xfeffb4, 0xfefb9f,
    0xfef768, 0xfef30d, 0xfeee8e, 0xfee9e7, 0xfee517, 0xfee01c, 0xfedaf4, 0xfed59b, 0xfed00f,
    0xfeca4e, 0xfec454, 0xfebe1e, 0xfeb7a8, 0xfeb0ef, 0xfea9ee, 0xfea2a0, 0xfe9b01, 0xfe930a,
    0xfe8ab7, 0xfe8201, 0xfe78e0, 0xfe6f4d, 0xfe653f, 0xfe5aac, 0xfe4f8b, 0xfe43cf, 0xfe376c,
    0xfe2a53, 0xfe1c74, 0xfe0dbd, 0xfdfe19, 0xfded73, 0xfddbaf, 0xfdc8b0, 0xfdb455, 0xfd9e75,
    0xfd86e5, 0xfd6d71, 0xfd51da, 0xfd33da, 0xfd131c, 0xfcef3b, 0xfcc7be, 0xfc9c12, 0xfc6b83,
    0xfc3533, 0xfbf80d, 0xfbb2ad, 0xfb634f, 0xfb079e, 0xfa9c7c, 0xfa1da9, 0xf98529, 0xf8ca51,
    0xf7e00e, 0xf6b1b5, 0xf51c91, 0xf2e185, 0xef8094, 0xe9c8ff, 0xde0a74, 0xb8e38f, 0x800000,
    0x800000, 0x800000, 0x800000, 0x800000, 0x000000,
};

/* Where each staged run of firmware words lands in a config, in address order.
 * The setup fills a config through this map and the runtime applies it through
 * the same runs, so both sides agree on the grouping without the config ever
 * carrying firmware addresses. */
const r4k_dvr2_coef_span r4k_dvr2_coef_spans[R4K_DVR2_COEF_SPANS] = {
    {0x009, R4K_DVR2_COEF_X_FLAGS, 2, false},     {0x00c, R4K_DVR2_COEF_X_GRAPH, 2, false},
    {0x05a, R4K_DVR2_COEF_X_SMOOTH, 2, false},    {0x074, R4K_DVR2_COEF_X_TAPS, 26, false},
    {0x0d6, R4K_DVR2_COEF_X_DELAY, 2, false},     {0x0d9, R4K_DVR2_COEF_X_RATE, 1, false},
    {0x400, R4K_DVR2_COEF_X_MIX, 5, false},       {0x620, R4K_DVR2_COEF_X_BANKS, 25, false},
    {0x012, R4K_DVR2_COEF_Y_GATE, 2, true},       {0x041, R4K_DVR2_COEF_Y_GRAPH, 12, true},
    {0x057, R4K_DVR2_COEF_Y_TANK, 143, true},     {0x0ea, R4K_DVR2_COEF_Y_PREDELAY_A, 1, true},
    {0x0ec, R4K_DVR2_COEF_Y_PREDELAY_B, 2, true}, {0x0ef, R4K_DVR2_COEF_Y_PREDELAY_C, 1, true},
    {0x0f1, R4K_DVR2_COEF_Y_OUTPUT, 97, true},    {0x430, R4K_DVR2_COEF_Y_MIXER, 6, true},
    {0x652, R4K_DVR2_COEF_Y_WEIGHTS, 4, true},
};

/* The H8 System Default page values the boot applies before the preset. */

enum { DVR2_ROTATION_TARGET = 0x438 };

static const int32_t k_rotation_trim[5] = {0x09278b, 0x09278b, 0xef7bbe, 0xef7bbe, 0x800000};

/* The address map and its accessors, defined with the late reflection section. */
static inline int32_t dvr2_x_word(const r4k_dvr2_state *state, uint32_t address);
static inline int32_t dvr2_y_word(const r4k_dvr2_state *state, uint32_t address);
static inline void dvr2_x_put(r4k_dvr2_state *state, uint32_t address, int32_t word);
static inline void dvr2_y_put(r4k_dvr2_state *state, uint32_t address, int32_t word);
static inline int32_t dvr2_x_read(const r4k_dvr2_state *state, uint32_t address);
static inline int32_t dvr2_y_read(const r4k_dvr2_state *state, uint32_t address);

/* --- tank ---------------------------------------------------------------- */

enum { TANK_WORD_MASK = 0xffffff };

/* Left shifts of an accumulator go through unsigned so a negative value stays
 * defined, then r4k_acc56 puts it back in range. */
static inline int64_t dvr2_tank_asl56(int64_t value) {
  return r4k_acc56((int64_t)((uint64_t)value << 1));
}

/* An accumulator read as a register or memory word: A1, clamped to 24 bits. */
static inline int32_t dvr2_tank_narrow(int64_t accumulator) {
  const int64_t high = accumulator >> 24;
  /* A1 is a plain 24 bit pattern unless the accumulator overflows it. */
  if ((uint64_t)(high + 0x800000) > TANK_WORD_MASK) {
    return accumulator < 0 ? (int32_t)0x800000 : 0x7fffff;
  }
  return (int32_t)((uint64_t)high & TANK_WORD_MASK);
}

/* An accumulator moved into a register: A1 with the same limiting, sign extended. */
static inline int32_t dvr2_tank_transfer24(int64_t accumulator) {
  return r4k_s24((uint32_t)dvr2_tank_narrow(accumulator));
}

static inline int64_t dvr2_tank_mul(int32_t s1, int32_t s2) {
  return 2 * (int64_t)r4k_s24((uint32_t)s1) * r4k_s24((uint32_t)s2);
}

static inline int64_t dvr2_tank_mul_su(int32_t s1, int32_t s2) {
  return 2 * (int64_t)r4k_s24((uint32_t)s1) * (int64_t)((uint32_t)s2 & TANK_WORD_MASK);
}

static inline int64_t dvr2_tank_dmac(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_acc56((accumulator >> 24) + dvr2_tank_mul(s1, s2));
}

void r4k_dvr2_tank_interpolate(r4k_dvr2_state *state, uint32_t r1, uint32_t r2, uint32_t r5) {
  int32_t x0;
  int32_t x1;
  int32_t y0;
  int32_t y1;
  int64_t a;
  int64_t b;
  for (int pass = 0; pass < 5; ++pass) {
    x1 = dvr2_x_word(state, r2);
    ++r2;
    y1 = dvr2_y_word(state, r5);
    ++r5;
    a = dvr2_tank_mul(y1, x1);
    x0 = dvr2_x_word(state, r1);
    y1 = dvr2_y_word(state, r5);
    ++r5;
    a = r4k_acc56(a + dvr2_tank_mul(x0, y1));
    dvr2_x_put(state, r1, x1);
    ++r1;
    y0 = dvr2_y_word(state, r5);
    ++r5;
    x1 = dvr2_x_word(state, r1);
    dvr2_x_put(state, r1, x0);
    ++r1;
    y1 = dvr2_y_word(state, r5);
    ++r5;
    a = r4k_acc56(a + dvr2_tank_mul(x1, y0));
    x1 = dvr2_x_word(state, r1);
    x0 = dvr2_y_word(state, r1);
    ++r1;
    b = dvr2_tank_mul_su(y1, x0);
    b = dvr2_tank_dmac(b, y1, x1);
    y1 = dvr2_y_word(state, r5);
    ++r5;
    a = r4k_acc56(a + b);
    x1 = dvr2_x_word(state, r1);
    x0 = dvr2_y_word(state, r1);
    --r1;
    b = dvr2_tank_mul_su(y1, x0);
    b = dvr2_tank_dmac(b, y1, x1);
    b = r4k_acc56(a + b);
    dvr2_x_put(state, r1, x1);
    dvr2_y_put(state, r1, x0);
    ++r1;
    b = dvr2_tank_asl56(b);
    /* P:0x030a stores the 48 bit accumulator to L:(r1)+. A value that does not
     * fit saturates there, so both halves take the saturation pattern instead of
     * the low word wrapping; B itself stays untouched for the shift below. */
    const int64_t stored = r4k_limit48(b);
    dvr2_x_put(state, r1, (int32_t)r4k_floor_step24(stored));
    dvr2_y_put(state, r1, (int32_t)((uint64_t)stored & TANK_WORD_MASK));
    ++r1;
    a = r4k_acc56((int64_t)((uint64_t)b << 3));
    dvr2_x_put(state, r2, dvr2_tank_narrow(a));
    ++r2;
  }
  /* P:0x030d */
  (void)x0;
  (void)x1;
  (void)y0;
  (void)y1;
  (void)a;
  (void)b;
}

/* The lattice rounds to the 24 bit grid and only its stores clamp. */
static inline int32_t dvr2_tank_lstore(int64_t a) {
  return (int32_t)r4k_floor_step24(r4k_limit48(a));
}

static inline int64_t dvr2_tank_lrnd(int64_t a) {
  return r4k_acc56(r4k_round_word(r4k_acc56(a)) * R4K_ACC_STEP);
}

static inline int32_t dvr2_tank_lx(const r4k_dvr2_state *s, uint32_t i) {
  return r4k_s24((uint32_t)dvr2_x_word(s, i));
}

static inline int32_t dvr2_tank_ly(const r4k_dvr2_state *s, uint32_t *r) {
  return r4k_s24((uint32_t)dvr2_y_word(s, (*r)++));
}

void r4k_dvr2_tank_prologue(r4k_dvr2_state *state, bool low_resolution) {
  r4k_dvr2_tank_prologue_regs(state, NULL, low_resolution);
}

void r4k_dvr2_tank_lattice(r4k_dvr2_state *s, r4k_dvr2_late_registers *restrict r) {
  uint32_t p = r->r1, c = r->r4;
  int32_t x0 = r->x0, x1 = dvr2_tank_lx(s, p), y0 = dvr2_tank_ly(s, &c), y1 = dvr2_tank_ly(s, &c);
  int64_t a = -r4k_mpy(y0, x0);
  dvr2_x_put(s, p++, x0);
  y0 = dvr2_tank_ly(s, &c);
  a = r4k_acc56(a - r4k_mpy(y1, x1));
  x0 = dvr2_tank_lx(s, p++);
  y1 = dvr2_tank_ly(s, &c);
  a = r4k_acc56(a - r4k_mpy(y0, x0));
  x0 = dvr2_tank_lx(s, p--);
  y0 = dvr2_tank_ly(s, &c);
  dvr2_x_put(s, p, x1);
  p += 2;
  a = r4k_acc56(a + r4k_mpy(x0, y1));
  x1 = dvr2_tank_lx(s, p);
  y1 = dvr2_tank_ly(s, &c);
  a = dvr2_tank_lrnd(a + r4k_mpy(x1, y0));
  dvr2_x_put(s, p--, x0);
  y0 = dvr2_tank_ly(s, &c);
  int64_t b = -r4k_mpy(y0, x0);
  y0 = dvr2_tank_ly(s, &c);
  b = r4k_acc56(b - r4k_mpy(x1, y0));
  x0 = dvr2_tank_lstore(a);
  b = r4k_acc56(b - r4k_mpy(x0, y1));
  dvr2_x_put(s, p, x0);
  p += 2;
  y1 = dvr2_tank_ly(s, &c);
  x1 = dvr2_tank_lx(s, p++);
  x0 = dvr2_tank_lx(s, p);
  y0 = dvr2_tank_ly(s, &c);
  b = r4k_acc56(b + r4k_mpy(y1, x1));
  dvr2_x_put(s, p--, x1);
  y1 = dvr2_tank_ly(s, &c);
  b = dvr2_tank_lrnd(b + r4k_mpy(y0, x0));
  y0 = dvr2_tank_ly(s, &c);
  a = -r4k_mpy(x1, y0);
  x1 = dvr2_tank_lstore(b);
  y0 = dvr2_tank_ly(s, &c);
  a = r4k_acc56(a - r4k_mpy(y0, x0));
  dvr2_x_put(s, p, x1);
  p += 2;
  y0 = dvr2_tank_ly(s, &c);
  a = r4k_acc56(a - r4k_mpy(y1, x1));
  x1 = dvr2_tank_lx(s, p++);
  x0 = dvr2_tank_lx(s, p);
  y1 = dvr2_tank_ly(s, &c);
  a = r4k_acc56(a + r4k_mpy(x1, y0));
  dvr2_x_put(s, p++, x1);
  y0 = dvr2_tank_ly(s, &c);
  a = dvr2_tank_lrnd(a + r4k_mpy(x0, y1));
  x0 = dvr2_tank_lx(s, p--);
  y1 = dvr2_tank_ly(s, &c);
  b = -r4k_mpy(y1, x1);
  x1 = dvr2_tank_lx(s, p--);
  y1 = dvr2_tank_lstore(a);
  b = r4k_acc56(b + r4k_mpy(y0, x0));
  y0 = dvr2_tank_ly(s, &c);
  b = dvr2_tank_lrnd(b - r4k_mpy(y1, y0));
  dvr2_x_put(s, p, y1);
  p += 2;
  r->r1 = p;
  r->r4 = c;
  r->n1 = 2;
  r->n5 = 4;
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

void r4k_dvr2_tank_ramp(r4k_dvr2_state *state, uint32_t r2, uint32_t r5, uint32_t r7) {
  int32_t x0;
  int32_t x1;
  int32_t y0;
  int32_t y1;
  int64_t a;
  int64_t b;
  const uint32_t n2 = 2;
  --r2;
  x0 = dvr2_x_word(state, r2);
  a = dvr2_tank_mul(x0, x0);
  y0 = dvr2_y_word(state, r5);
  ++r5;
  x1 = dvr2_tank_narrow(a);
  y1 = dvr2_y_word(state, r5);
  ++r5;
  a = dvr2_tank_mul(x1, y0);
  a = r4k_acc56(a + dvr2_tank_mul(x0, y1));
  a = dvr2_tank_asl56(a);
  x0 = dvr2_tank_narrow(a);
  a = dvr2_tank_mul(x0, x0);
  y0 = dvr2_y_word(state, r5);
  ++r5;
  b = dvr2_tank_mul(y0, x0);
  y1 = dvr2_tank_narrow(a);
  x1 = dvr2_tank_narrow(b);
  a = dvr2_tank_mul(y1, x1);
  y1 = dvr2_y_word(state, r5);
  a = r4k_acc56(a + (int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP);
  x1 = dvr2_tank_narrow(a);
  a = dvr2_tank_mul(y1, x1);
  r2 -= n2;
  dvr2_y_put(state, r7, dvr2_tank_narrow(a));
  x0 = dvr2_x_word(state, r2);
  r2 -= n2;
  b = dvr2_tank_mul(y0, x0);
  a = dvr2_tank_mul(x0, x0);
  for (int pass = 0; pass < 4; ++pass) {
    x1 = dvr2_tank_narrow(b);
    y1 = dvr2_tank_narrow(a);
    a = dvr2_tank_mul(y1, x1);
    a = r4k_acc56(a + (int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP);
    x0 = dvr2_x_word(state, r2);
    r2 -= n2;
    b = dvr2_tank_mul(y0, x0);
    dvr2_x_put(state, r2 + 5, dvr2_tank_narrow(a));
    a = dvr2_tank_mul(x0, x0);
  }
}

void r4k_dvr2_tank_prologue_regs(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r,
                                 bool low_resolution) {
  int32_t x0 = 0;
  int32_t y0 = 0;
  int64_t a = 0;
  int64_t b = 0;
  uint32_t r1, r2, r3, r4, r5, r6, r7;
  r6 = 0x43;
  /* P:0x02f1 */
  r7 = (uint32_t)dvr2_y_word(state, r6) & TANK_WORD_MASK;
  ++r6;
  r2 = 0xf4;
  r1 = 0x60c;
  r5 = 0x639;
  x0 = dvr2_y_word(state, r7);
  dvr2_x_put(state, r2, x0);
  r4k_dvr2_tank_interpolate(state, r1, r2, r5);
  r4k_dvr2_tank_ramp(state, 0xfe, 0x652, r7);
  r2 = 0xf1;
  /* P:0x032c..0x0347: steps four LCGs (X:0xf0..0xf3); only Lo Res adds their sum, its noise. */
  r3 = 0xf0;
  r4 = 0x607;
  r5 = 0x609;
  for (int pass = 0; pass < 4; ++pass) {
    x0 = dvr2_x_word(state, r3);
    y0 = dvr2_y_word(state, r4);
    ++r4;
    b = dvr2_tank_mul(y0, x0);
    a = (int64_t)((uint32_t)dvr2_y_word(state, r4) & TANK_WORD_MASK);
    --r4;
    b = r4k_acc56((b >> 1) + a);
    const int32_t next = r4k_s24((uint32_t)((uint64_t)b & TANK_WORD_MASK));
    b = (int64_t)next * R4K_ACC_STEP;
    a = (int64_t)r4k_s24((uint32_t)x0) * (R4K_ACC_STEP / 2);
    dvr2_x_put(state, r3, next);
    ++r3;
    /* P:0x0336 stores y:(r5)+ for the first two passes, y:(r5) for the third,
     * and the fourth pass has no y store at all. */
    if (pass < 3) {
      dvr2_y_put(state, r5, next);
      if (pass != 2) {
        ++r5;
      }
    }
  }
  /* P:0x0348 */
  b = r4k_acc56(b + (int64_t)r4k_s24((uint32_t)dvr2_y_word(state, r5)) * R4K_ACC_STEP);
  --r5;
  b = r4k_acc56(b + (int64_t)r4k_s24((uint32_t)dvr2_y_word(state, r5)) * R4K_ACC_STEP);
  --r5;
  b = r4k_acc56(b + (int64_t)r4k_s24((uint32_t)dvr2_y_word(state, r5)) * R4K_ACC_STEP);
  --r5;
  b = r4k_acc56(b >> 20);
  x0 = r4k_s24((uint32_t)dvr2_y_word(state, r7));
  ++r7;
  if (low_resolution) {
    b = r4k_acc56(b + (int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP);
  } else {
    /* move x0,b lands in B1, so the following ASR keeps the accumulator scale. */
    b = (int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP;
  }
  b = r4k_acc56(b >> 2);
  /* P:0x0350/0x0351: r4 = Y:0x0044 and r1 = Y:0x0045, both through (r6)+. */
  r4 = (uint32_t)dvr2_y_word(state, r6) & TANK_WORD_MASK;
  ++r6;
  r1 = (uint32_t)dvr2_y_word(state, r6) & TANK_WORD_MASK;
  ++r6;
  x0 = dvr2_tank_transfer24(b);
  if (r != NULL) {
    r->a = a;
    r->b = b;
    r->x0 = x0;
    r->x1 = 0;
    r->y0 = y0;
    r->y1 = 0;
    r->r1 = r1;
    r->r4 = r4;
    r->r6 = r6;
    r->r7 = r7;
    r->r2 = r2;
    r->r3 = r3;
    r->r5 = r5;
    r->n1 = 7;
    r->n2 = 2;
    r->m5 = TANK_WORD_MASK;
  }
}

/* --- late reflections ---------------------------------------------------- */

/* The late section's Rn + Nn: linear, or a wrap in the block Mn marks; no other modes. */
static inline uint32_t dvr2_late_step(uint32_t address, int32_t n, uint32_t mask) {
  if (R4K_LIKELY(mask != 0xffffff)) {
    return (address & ~mask) | ((address + (uint32_t)n) & mask);
  }
  return (address + (uint32_t)n) & 0xffffff;
}

/* The firmware's low banks are split into the state groups that own them, and
 * the delay memory above X:0x180000. Every word the port models sits in one of
 * the compact groups the map below names, so the storage is only the words
 * actually used while the registers keep firmware addresses and their
 * translated pointer arithmetic stays valid. A word the port does not model
 * reads 0 and ignores writes. */
#define DVR2_X_GROUPS(X)                                                                           \
  X(0x000, 0x20, x_control)                                                                        \
  X(0x058, 0x04, x_smoothing)                                                                      \
  X(0x05e, 0x10, x_lattice)                                                                        \
  X(0x074, 0x56, x_lines)                                                                          \
  X(0x0d2, 0x0d, x_late)                                                                           \
  X(0x0e8, 0x16, x_tank_scratch)                                                                   \
  X(0x100, 0xc8, x_decimator)                                                                      \
  X(0x400, 0x05, x_mix_gains)                                                                      \
  X(0x405, 0x04, x_job)                                                                            \
  X(0x409, 0x10, x_dry)                                                                            \
  X(0x600, 0x06, x_accumulators)                                                                   \
  X(0x60c, 0x2d, x_tank)                                                                           \
  X(0x700, 0x40, x_mix_belt)                                                                       \
  X(0x740, 0x40, x_wet_belt)                                                                       \
  X(0x781, 0x02, x_dc)

#define DVR2_Y_GROUPS(X)                                                                           \
  X(0x000, 0x20, y_control)                                                                        \
  X(0x041, 0x0c, y_graph)                                                                          \
  X(0x057, 0xfb, y_tank)                                                                           \
  X(0x280, 0x64, y_interp_left)                                                                    \
  X(0x300, 0x64, y_interp_right)                                                                   \
  X(0x400, 0x05, y_wet_gain)                                                                       \
  X(0x420, 0x20, y_mixer)                                                                          \
  X(0x440, 0x04, y_peaks)                                                                          \
  X(0x444, 0x24, y_status)                                                                         \
  X(0x601, 0x05, y_tap_state)                                                                      \
  X(0x607, 0x05, y_filter_state)                                                                   \
  X(0x60c, 0x14, y_bank_state)                                                                     \
  X(0x639, 0x19, y_bank_gain)                                                                      \
  X(0x652, 0x04, y_weights)                                                                        \
  X(0x781, 0x02, y_dc)

#define DVR2_BOUNDS(address, words, field)                                                         \
  _Static_assert((address) + (words) <= 0x800, #field " runs past the low bank");                  \
  _Static_assert((int)offsetof(r4k_dvr2_state, field) - (address) * 4 > INT16_MIN,                 \
                 #field " offset map underflows");                                                 \
  _Static_assert((int)offsetof(r4k_dvr2_state, field) - (address) * 4 <= INT16_MAX,                \
                 #field " offset map overflows");
DVR2_X_GROUPS(DVR2_BOUNDS)
DVR2_Y_GROUPS(DVR2_BOUNDS)
#undef DVR2_BOUNDS

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-designator"
#pragma clang diagnostic ignored "-Winitializer-overrides"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Woverride-init"
#endif
/* Each entry is the group's byte offset in the state less four bytes per
 * address step, so state + entry + address * 4 names the word; an address the
 * port does not model is INT16_MIN. */
static const int16_t k_x_offset[0x800] = {[0 ... 0x7ff] = INT16_MIN,
#define DVR2_MAP(address, words, field)                                                            \
  [address... address + (words) - 1] = (int16_t)(offsetof(r4k_dvr2_state, field) - (address) * 4),
                                          DVR2_X_GROUPS(DVR2_MAP)
#undef DVR2_MAP
};

static const int16_t k_y_offset[0x800] = {[0 ... 0x7ff] = INT16_MIN,
#define DVR2_MAP(address, words, field)                                                            \
  [address... address + (words) - 1] = (int16_t)(offsetof(r4k_dvr2_state, field) - (address) * 4),
                                          DVR2_Y_GROUPS(DVR2_MAP)
#undef DVR2_MAP
};
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#undef DVR2_X_GROUPS
#undef DVR2_Y_GROUPS

static inline const int32_t *dvr2_x_peek(const r4k_dvr2_state *state, uint32_t address) {
  if (address < 0x800) {
    const int32_t offset = k_x_offset[address];
    if (offset == INT16_MIN) {
      return NULL;
    }
    return (const int32_t *)((const char *)state + offset) + address;
  }
  if (address - R4K_DVR2_LONG_BASE < R4K_DVR2_LONG_WORDS) {
    return &state->long_state[address - R4K_DVR2_LONG_BASE];
  }
  if (address - 0x1a1000u < R4K_DVR2_RAMP_WORDS) {
    return &r4k_dvr2_ramp_table[address - 0x1a1000u];
  }
  return NULL;
}

static inline const int32_t *dvr2_y_peek(const r4k_dvr2_state *state, uint32_t address) {
  if (address < 0x800) {
    const int32_t offset = k_y_offset[address];
    if (offset == INT16_MIN) {
      return NULL;
    }
    return (const int32_t *)((const char *)state + offset) + address;
  }
  return NULL;
}

/* A map entry pairs a group's byte offset with the word index inside it, so an
 * access below the low bank keeps one scaled addressing mode. INT16_MIN marks a
 * word the port does not model; addresses above the low bank take the routines
 * under the accessors, which cover the long words, the ramp table and the
 * dropped writes. */
static inline const int32_t *dvr2_low_word(const r4k_dvr2_state *state, int32_t offset,
                                           uint32_t address) {
  return (const int32_t *)((const char *)state + offset) + address;
}

static inline int32_t *dvr2_low_slot(r4k_dvr2_state *state, int32_t offset, uint32_t address) {
  return (int32_t *)((char *)state + offset) + address;
}

static int32_t dvr2_x_high_word(const r4k_dvr2_state *state, uint32_t address) {
  const uint32_t long_index = address - R4K_DVR2_LONG_BASE;
  const uint32_t ramp_index = address - 0x1a1000u;
  if (long_index < R4K_DVR2_LONG_WORDS) {
    return state->long_state[long_index];
  }
  if (ramp_index < R4K_DVR2_RAMP_WORDS) {
    /* A no-op after the guard, and what keeps the read provably inside the table. */
    return r4k_dvr2_ramp_table[ramp_index & (R4K_DVR2_RAMP_WORDS - 1)];
  }
  return 0;
}

/* The ramp is a firmware table, not state: a store to it is dropped so no caller
 * can modify read-only memory. */
static void dvr2_x_high_put(r4k_dvr2_state *state, uint32_t address, int32_t word) {
  if (address - R4K_DVR2_LONG_BASE < R4K_DVR2_LONG_WORDS) {
    state->long_state[address - R4K_DVR2_LONG_BASE] = word;
  }
}

static inline int32_t dvr2_x_word(const r4k_dvr2_state *state, uint32_t address) {
  if (R4K_LIKELY(address < 0x800)) {
    const int32_t offset = k_x_offset[address];
    if (R4K_LIKELY(offset != INT16_MIN)) {
      return *dvr2_low_word(state, offset, address);
    }
    return 0;
  }
  return dvr2_x_high_word(state, address);
}

static inline int32_t dvr2_y_word(const r4k_dvr2_state *state, uint32_t address) {
  if (R4K_LIKELY(address < 0x800)) {
    const int32_t offset = k_y_offset[address];
    if (R4K_LIKELY(offset != INT16_MIN)) {
      return *dvr2_low_word(state, offset, address);
    }
  }
  return 0;
}

static inline int32_t dvr2_x_read(const r4k_dvr2_state *state, uint32_t address) {
  if (R4K_LIKELY(address < 0x800)) {
    const int32_t offset = k_x_offset[address];
    if (R4K_LIKELY(offset != INT16_MIN)) {
      return r4k_s24((uint32_t)*dvr2_low_word(state, offset, address));
    }
    return 0;
  }
  return r4k_s24((uint32_t)dvr2_x_high_word(state, address));
}

static inline int32_t dvr2_y_read(const r4k_dvr2_state *state, uint32_t address) {
  if (R4K_LIKELY(address < 0x800)) {
    const int32_t offset = k_y_offset[address];
    if (R4K_LIKELY(offset != INT16_MIN)) {
      return r4k_s24((uint32_t)*dvr2_low_word(state, offset, address));
    }
  }
  return 0;
}

static inline void dvr2_x_put(r4k_dvr2_state *state, uint32_t address, int32_t word) {
  if (R4K_LIKELY(address < 0x800)) {
    const int32_t offset = k_x_offset[address];
    if (R4K_LIKELY(offset != INT16_MIN)) {
      *dvr2_low_slot(state, offset, address) = word;
      return;
    }
  }
  dvr2_x_high_put(state, address, word);
}

static inline void dvr2_y_put(r4k_dvr2_state *state, uint32_t address, int32_t word) {
  if (R4K_LIKELY(address < 0x800)) {
    const int32_t offset = k_y_offset[address];
    if (R4K_LIKELY(offset != INT16_MIN)) {
      *dvr2_low_slot(state, offset, address) = word;
    }
  }
}

/* A firmware store and a host store differ only in who asks for them. */
static inline void dvr2_x_write(r4k_dvr2_state *state, uint32_t address, int32_t word) {
  dvr2_x_put(state, address, word);
}

bool r4k_dvr2_bank_mapped(const r4k_dvr2_state *state, int space, uint32_t address) {
  if (address >= R4K_DVR2_WORDS) {
    return false;
  }
  if (space == 0) {
    return dvr2_x_peek(state, address) != NULL;
  }
  return space == 1 ? dvr2_y_peek(state, address) != NULL : false;
}

int32_t r4k_dvr2_bank_read(const r4k_dvr2_state *state, int space, uint32_t address) {
  if (address >= R4K_DVR2_WORDS) {
    return 0;
  }
  if (space == 0) {
    return dvr2_x_word(state, address);
  }
  return space == 1 ? dvr2_y_word(state, address) : 0;
}

void r4k_dvr2_bank_write(r4k_dvr2_state *state, int space, uint32_t address, int32_t word) {
  if (address >= R4K_DVR2_WORDS) {
    return;
  }
  if (space == 0) {
    dvr2_x_put(state, address, word);
  } else if (space == 1) {
    dvr2_y_put(state, address, word);
  }
}

static inline int64_t dvr2_late_tap(const r4k_dvr2_state *state, r4k_dvr2_late_registers *r,
                                    int64_t sum, int32_t n) {
  r->x0 = dvr2_x_read(state, r->r3);
  r->y0 = dvr2_y_read(state, r->r5++);
  r->r3 = dvr2_late_step(r->r3, n, r->m3);
  return r4k_mac(sum, r->x0, r->y0);
}

/* The two FIRs skip history words at different taps; separate loops keep the
 * address steps constant. */
static inline int64_t dvr2_late_fir(const r4k_dvr2_state *state, r4k_dvr2_late_registers *r,
                                    unsigned taps) {
  int64_t sum = 0;
  if (taps == 5) {
    for (unsigned tap = 0; tap < 3; ++tap) {
      sum = dvr2_late_tap(state, r, sum, 1);
    }
    sum = dvr2_late_tap(state, r, sum, 4);
    sum = dvr2_late_tap(state, r, sum, 1);
  } else {
    for (unsigned tap = 0; tap < 6; ++tap) {
      sum = dvr2_late_tap(state, r, sum, 1);
    }
    sum = dvr2_late_tap(state, r, sum, 2);
  }
  return r4k_acc56(r4k_round_word(sum) * R4K_ACC_STEP);
}

static inline int64_t dvr2_late_gate(r4k_dvr2_state *state, r4k_dvr2_late_registers *r,
                                     int64_t signal, unsigned meter, bool low_resolution,
                                     int64_t *other) {
  if (!low_resolution && (dvr2_x_read(state, r->r1) & 1) == 0) {
    return signal;
  }
  r->r1 = dvr2_late_step(r->r1, 1, r->m1);
  dvr2_x_write(state, r->r1, r4k_store24(signal));
  r->r1 = dvr2_late_step(r->r1, 1, r->m1);
  const int32_t previous = dvr2_x_read(state, meter);
  const int64_t amplitude = signal < 0 ? -signal : signal;
  const int64_t delta = amplitude - r4k_word_acc(previous);
  const int32_t gain = delta > 0 ? 0x7fffff : dvr2_y_read(state, 0x13);
  const int64_t peak = r4k_mac(r4k_word_acc(previous), r4k_store24(delta), gain);
  dvr2_x_write(state, meter, r4k_store24(peak));
  const int32_t increment = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_late_step(r->r1, -1, r->m1);
  const int32_t shifts = (peak < r4k_word_acc(0x400000)) + (peak < r4k_word_acc(0x200000)) +
                         (peak < r4k_word_acc(0x100000));
  const unsigned shift = ((uint32_t)(shifts * increment)) & 31;
  const int32_t sample = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_late_step(r->r1, -1, r->m1);
  r->x0 = -0x1000;
  r->x1 = 0x200000;
  r->y0 = 0x100000;
  r->y1 = increment;
  *other = r4k_word_acc(shifts * increment);
  /* AND clears A1's low bits without changing the extension after ASL. */
  const int64_t scaled = r4k_acc56((int64_t)((uint64_t)r4k_word_acc(sample) << shift));
  return (scaled & ~(INT64_C(0xfff) * R4K_ACC_STEP)) >> shift;
}

static inline void dvr2_late_filters(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r,
                                     bool low_resolution) {
  r->m3 = 7;
  r->n3 = 2;
  r->r2 = 0xd2;
  r->r0 = dvr2_late_step(r->r0, 1, r->m0);
  dvr2_y_put(state, r->r4, (int32_t)r->r0);
  r->r4 = dvr2_late_step(r->r4, r->n4, r->m4);
  r->n0 = dvr2_y_read(state, r->r7++);
  int64_t a = dvr2_late_fir(state, r, 5);
  r->x1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_late_step(r->r0, r->n0, r->m0);
  r->r1 = (uint32_t)dvr2_y_read(state, r->r4++) & 0xffffff;
  dvr2_x_write(state, r->r0, r4k_store24(a));
  r->r0 = dvr2_late_step(r->r0, 1, r->m0);
  r->n0 = dvr2_y_read(state, r->r7++);
  int64_t b = r->b;
  a = dvr2_late_gate(state, r, r4k_word_acc(r->x1), 0x12, low_resolution, &b);
  dvr2_x_write(state, r->r2++, r4k_store24(a));

  b = dvr2_late_fir(state, r, 7);
  r->x1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_late_step(r->r0, r->n0, r->m0);
  dvr2_x_write(state, r->r0, r4k_store24(b));
  r->r0 = dvr2_late_step(r->r0, 1, r->m0);
  r->n0 = dvr2_y_read(state, r->r7++);
  b = dvr2_late_gate(state, r, r4k_word_acc(r->x1), 0x14, low_resolution, &a);
  dvr2_x_write(state, r->r2++, r4k_store24(b));

  a = dvr2_late_fir(state, r, 7);
  a = dvr2_late_gate(state, r, a, 0x14, low_resolution, &b);
  dvr2_x_write(state, r->r2++, r4k_store24(a));
  b = dvr2_late_fir(state, r, 5);
  r->x1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_late_step(r->r0, r->n0, r->m0);
  dvr2_x_write(state, r->r0, r4k_store24(b));
  r->m0 = 0xffffff;
  b = dvr2_late_gate(state, r, r4k_word_acc(r->x1), 0x15, low_resolution, &a);
  dvr2_x_write(state, r->r2++, r4k_store24(b));
  r->m3 = r->m0;
  r->a = a;
  r->b = b;
}

static inline int32_t dvr2_late_state_read(const r4k_dvr2_state *state, r4k_dvr2_late_registers *r,
                                           int32_t delta) {
  const int32_t word = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_late_step(r->r1, delta, r->m1);
  return word;
}

static inline void dvr2_late_state_write(r4k_dvr2_state *state, r4k_dvr2_late_registers *r,
                                         int32_t delta, int32_t value) {
  dvr2_x_write(state, r->r1, value);
  r->r1 = dvr2_late_step(r->r1, delta, r->m1);
}

static inline int64_t dvr2_late_macr(int64_t sum, int32_t x, int32_t y) {
  return r4k_acc56(r4k_round_word(r4k_mac(sum, x, y)) * R4K_ACC_STEP);
}

static inline void dvr2_late_allpass_lane(r4k_dvr2_state *state,
                                          r4k_dvr2_late_registers *restrict r, int32_t sample,
                                          bool first) {
  int32_t y0 = dvr2_y_read(state, r->r4++);
  int32_t x1 = dvr2_x_read(state, r->r1);
  int64_t a = dvr2_late_macr(r4k_mpy(y0, sample), x1, y0);
  dvr2_late_state_write(state, r, 1, sample);
  int32_t x0 = r4k_store24(a);
  y0 = dvr2_y_read(state, r->r4++);
  if (first) {
    x1 = dvr2_x_read(state, r->r1);
  }
  int32_t y1 = dvr2_y_read(state, r->r4++);
  a = r4k_mpy(-x0, y0);
  dvr2_late_state_write(state, r, 1, x0);
  y0 = dvr2_y_read(state, r->r4++);
  a = r4k_mac(a, -x1, y1);
  x0 = dvr2_late_state_read(state, r, 1);
  y1 = dvr2_y_read(state, r->r4++);
  a = r4k_mac(a, -x0, y0);
  x0 = dvr2_late_state_read(state, r, -1);
  y0 = dvr2_y_read(state, r->r4++);
  dvr2_late_state_write(state, r, r->n1, x1);
  a = r4k_mac(a, x0, y1);
  x1 = dvr2_x_read(state, r->r1);
  y1 = dvr2_y_read(state, r->r4++);
  a = dvr2_late_macr(a, x1, y0);
  dvr2_late_state_write(state, r, -1, x0);
  y0 = dvr2_y_read(state, r->r4++);
  int64_t b = r4k_mpy(-x0, y0);
  y0 = dvr2_y_read(state, r->r4++);
  b = r4k_mac(b, -x1, y0);
  x0 = r4k_store24(a);
  b = r4k_mac(b, -x0, y1);
  dvr2_late_state_write(state, r, r->n1, x0);
  y1 = dvr2_y_read(state, r->r4++);
  x1 = dvr2_late_state_read(state, r, 1);
  x0 = dvr2_x_read(state, r->r1);
  y0 = dvr2_y_read(state, r->r4++);
  b = r4k_mac(b, y1, x1);
  dvr2_late_state_write(state, r, -1, x1);
  y1 = dvr2_y_read(state, r->r4++);
  b = dvr2_late_macr(b, x0, y0);
  y0 = dvr2_y_read(state, r->r4++);
  a = r4k_mpy(-x1, y0);
  x1 = r4k_store24(b);
  y0 = dvr2_y_read(state, r->r4++);
  a = r4k_mac(a, -x0, y0);
  dvr2_late_state_write(state, r, r->n1, x1);
  y0 = dvr2_y_read(state, r->r4++);
  a = r4k_mac(a, -x1, y1);
  x1 = dvr2_late_state_read(state, r, 1);
  x0 = dvr2_x_read(state, r->r1);
  y1 = dvr2_y_read(state, r->r4++);
  a = r4k_mac(a, x1, y0);
  dvr2_late_state_write(state, r, 1, x1);
  y0 = dvr2_y_read(state, r->r4++);
  a = dvr2_late_macr(a, x0, y1);
  x0 = dvr2_late_state_read(state, r, -1);
  y1 = dvr2_y_read(state, r->r4++);
  b = r4k_mpy(-x1, y1);
  r->r1 = dvr2_late_step(r->r1, -1, r->m1);
  y1 = r4k_store24(a);
  b = r4k_mac(b, x0, y0);
  y0 = dvr2_y_read(state, r->r4++);
  b = dvr2_late_macr(b, -y1, y0);
  dvr2_late_state_write(state, r, r->n1, y1);
  dvr2_late_state_write(state, r, 1, r4k_store24(b));
  x0 = r4k_store24(b);
  a = r4k_mpy(x0, dvr2_y_read(state, r->r4++));
  x1 = dvr2_late_state_read(state, r, 1);
  a = r4k_mac(a, x1, dvr2_y_read(state, r->r4++));
  x1 = dvr2_late_state_read(state, r, -1);
  y0 = dvr2_y_read(state, r->r4++);
  a = dvr2_late_macr(a, -x1, y0);
  dvr2_late_state_write(state, r, 1, x0);
  dvr2_late_state_write(state, r, 1, r4k_store24(a));
  r->a = r4k_acc56(16 * a);
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static inline void dvr2_late_output(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r) {
  r->r3 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->r0 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->r4 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->r1 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->n0 = 2;
  r->n1 = 2;
  r->n5 = 4;
  const int32_t enabled = dvr2_x_read(state, r->r3);
  for (unsigned lane = 0; lane < 4; ++lane) {
    const bool final = lane == 3;
    const int32_t sample = enabled == 0 ? dvr2_x_read(state, r->r0) : 0;
    dvr2_late_allpass_lane(state, r, r4k_store24(r4k_word_acc(sample) >> 3), lane == 0);
    dvr2_x_write(state, r->r0, r4k_store24(r->a));
    if (!final) {
      r->r0 = dvr2_late_step(r->r0, 1, r->m0);
    }
  }
  r->r4 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->r2 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->r6 = (uint32_t)dvr2_y_read(state, r->r6);
  r->r3 = (uint32_t)dvr2_y_read(state, r->r6++);
  r->r0 = (uint32_t)dvr2_y_read(state, r->r6++);
}

/* --- delay network ------------------------------------------------------- */

enum { DELAY_WORD_MASK = 0xffffff };

/* M1 and M2 hold 0x3fff through the whole section and the other modulo
 * registers 0xffffff, so the steps below name their divisor instead of
 * reloading the register. */
enum { DELAY_BLOCK_MASK = 0x3fff };

/* A 24 bit read of an accumulator, as P:0x556 and the memory stores do it: A1
 * unless the extension word is not its sign, in which case it limits. */
static inline bool dvr2_delay_limited24(int64_t value, int32_t *result) {
  const uint32_t extension = (uint32_t)((uint64_t)value >> 48) & 0xff;
  const uint32_t high = (uint32_t)((uint64_t)value >> 24) & DELAY_WORD_MASK;
  if ((extension == 0 && high <= 0x7fffff) || (extension == 0xff && high >= 0x800000)) {
    *result = r4k_s24(high);
    return false;
  }
  *result = (extension & 0x80) != 0 ? (int32_t)-0x800000 : 0x7fffff;
  return true;
}

static inline int32_t dvr2_delay_narrow(int64_t value) {
  int32_t result;
  dvr2_delay_limited24(value, &result);
  return result;
}

static inline int64_t dvr2_delay_mpysu(int32_t x, int32_t y) {
  return r4k_acc56(2 * (int64_t)x * (int64_t)((uint32_t)y & DELAY_WORD_MASK));
}

static inline int64_t dvr2_delay_dmacss(int64_t value, int32_t x, int32_t y) {
  return r4k_acc56((value >> 24) + 2 * (int64_t)x * y);
}

/* The 24 bit field writes of P:0x56d..P:0x571 touch B1 only; B0 and B2 stay. */
static inline uint32_t dvr2_delay_b1(int64_t value) {
  return (uint32_t)((uint64_t)value >> 24) & DELAY_WORD_MASK;
}

static inline int64_t dvr2_delay_set_b1(int64_t value, uint32_t field) {
  return r4k_acc56((value & ~((int64_t)DELAY_WORD_MASK << 24)) |
                   ((int64_t)(field & DELAY_WORD_MASK) << 24));
}

/* The delay unit's Rn + Nn: linear, or the modulo step of the block Mn marks. */
static inline uint32_t dvr2_delay_step(uint32_t address, int32_t n, uint32_t mask) {
  if (mask == DELAY_WORD_MASK) {
    return (address + (uint32_t)n) & DELAY_WORD_MASK;
  }
  return r4k_modulo_step(address, n, mask);
}

static inline void dvr2_delay_y_write(r4k_dvr2_state *state, uint32_t address, int32_t word) {
  if (address < R4K_DVR2_WORDS) {
    dvr2_y_put(state, address, word);
  }
}

/* The L: operand pairs A1 with X memory and A0 with Y memory. A limited read
 * of one of the four accumulators supplies a full scale low word. */
static inline int64_t dvr2_delay_long_read(const r4k_dvr2_state *state, uint32_t address) {
  const uint64_t bits =
      ((uint64_t)((uint32_t)dvr2_x_read(state, address) & DELAY_WORD_MASK) << 24) |
      ((uint32_t)dvr2_y_read(state, address) & DELAY_WORD_MASK);
  return r4k_acc56((int64_t)(bits & UINT64_C(0x7fffffffffff)) -
                   (int64_t)(bits & UINT64_C(0x800000000000)));
}

static inline void dvr2_delay_long_write(r4k_dvr2_state *state, uint32_t address, int64_t value) {
  int32_t high;
  const bool limited = dvr2_delay_limited24(value, &high);
  dvr2_x_write(state, address, high);
  dvr2_delay_y_write(state, address,
                     limited ? (high < 0 ? 0 : 0xffffff)
                             : r4k_s24((uint32_t)((uint64_t)value & DELAY_WORD_MASK)));
}

/* P:0x559..P:0x561 gate on the flags of a comparison only, and a conditional
 * instruction leaves them alone, so only subtraction flags are ever read. */
typedef struct {
  bool n, z, v;
} DELAY_CONDITIONS;

static DELAY_CONDITIONS dvr2_delay_flags_sub(int64_t result, int64_t source, int64_t destination) {
  const int64_t value = r4k_acc56(result);
  const bool n = (value >> 55) & 1;
  const bool v =
      (((source >> 55) ^ (destination >> 55)) & ((value >> 55) ^ (destination >> 55))) & 1;
  return (DELAY_CONDITIONS){.n = n, .z = value == 0, .v = v};
}

static inline bool dvr2_delay_is_gt(DELAY_CONDITIONS f) { return !f.z && f.n == f.v; }
static inline bool dvr2_delay_is_lt(DELAY_CONDITIONS f) { return f.n != f.v; }
static inline bool dvr2_delay_is_ge(DELAY_CONDITIONS f) { return f.n == f.v; }
static inline bool dvr2_delay_is_mi(DELAY_CONDITIONS f) { return f.n != f.v; }

/* P:0x551..P:0x57c, repeated at P:0x57d and P:0x5a9. All three copies are the
 * same instruction sequence except for the last two stores: the first two copy
 * B then y1 to Y:(r4)-, the third swaps them. */
static inline void dvr2_delay_tap(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r,
                                  int64_t *ap, int64_t *bp, bool swapped) {
  int64_t b = *bp;
  DELAY_CONDITIONS f;
  r->x0 = dvr2_x_read(state, r->r2);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_delay_step(r->r5, 1, DELAY_WORD_MASK);
  int64_t a = r4k_mac(0, r->y0, r->x0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_delay_step(r->r5, 1, DELAY_WORD_MASK);
  a = r4k_acc56(a + r4k_word_acc(r->y1));
  r->x0 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_delay_step(r->r1, 1, DELAY_BLOCK_MASK);
  r->y0 = dvr2_y_read(state, r->r7);
  r->x1 = dvr2_delay_narrow(a);
  a = r4k_word_acc(r->x0);
  a = r4k_mac(a, r->x1, r->y0);
  r->x0 = 0x400000; /* #$40, left aligned like every 24 bit immediate. */
  r->x1 = dvr2_delay_narrow(a);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_delay_step(r->r5, 1, DELAY_WORD_MASK);
  /* A conditional instruction annuls its flag update, so a whole if-chain is
   * gated by the comparison in front of it. */
  f = dvr2_delay_flags_sub(a - r4k_word_acc(r->x0), r4k_word_acc(r->x0), a);
  r->x0 = -0x400000;
  if (dvr2_delay_is_gt(f)) {
    a = r4k_acc56(a - r4k_word_acc(r->y1));
    a = r4k_acc56(-a);
  }
  {
    const int32_t next_y0 = dvr2_delay_narrow(b);
    b = r4k_word_acc(r->y0);
    r->y0 = next_y0;
  }
  if (dvr2_delay_is_gt(f)) {
    b = r4k_acc56(-b);
  }
  {
    const int32_t next_x1 = dvr2_delay_narrow(a);
    a = r4k_word_acc(r->x1);
    r->x1 = next_x1;
  }
  f = dvr2_delay_flags_sub(a - r4k_word_acc(r->x0), r4k_word_acc(r->x0), a);
  if (dvr2_delay_is_lt(f)) {
    a = r4k_acc56(a + r4k_word_acc(r->y1));
    a = r4k_acc56(-a);
  }
  if (dvr2_delay_is_lt(f)) {
    b = r4k_acc56(-b);
  }
  if (dvr2_delay_is_ge(f)) {
    a = r4k_word_acc(r->x1);
  }
  r->x1 = dvr2_delay_narrow(a);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_delay_step(r->r5, 1, DELAY_WORD_MASK);
  dvr2_delay_y_write(state, r->r7, dvr2_delay_narrow(b));
  r->r7 = dvr2_delay_step(r->r7, 1, DELAY_WORD_MASK);
  a = r4k_mac(0, r->x1, r->y0);
  b = dvr2_delay_long_read(state, r->r1);
  r->r1 = dvr2_delay_step(r->r1, -1, DELAY_BLOCK_MASK);
  a = r4k_acc56(a - b);
  r->x0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_delay_step(r->r5, 1, DELAY_WORD_MASK);
  r->y0 = r4k_s24((uint32_t)((uint64_t)a & DELAY_WORD_MASK));
  r->y1 = r4k_s24((uint32_t)((uint64_t)(a >> 24) & DELAY_WORD_MASK));
  a = dvr2_delay_mpysu(r->x0, r->y0);
  a = dvr2_delay_dmacss(a, r->x0, r->y1);
  dvr2_x_write(state, r->r1, r->x1);
  r->r1 = dvr2_delay_step(r->r1, 1, DELAY_BLOCK_MASK);
  a = r4k_acc56(a + b);
  dvr2_delay_long_write(state, r->r1, a);
  r->r1 = dvr2_delay_step(r->r1, 1, DELAY_BLOCK_MASK);
  b = 0;
  a = r4k_acc56(a >> 15);
  b = dvr2_delay_set_b1(b, (uint32_t)a);
  b = dvr2_delay_set_b1(b, dvr2_delay_b1(b) >> 1);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_delay_step(r->r5, r->n5, DELAY_WORD_MASK);
  r->y1 = dvr2_y_read(state, 0x12);
  b = dvr2_delay_set_b1(b, dvr2_delay_b1(b) & (uint32_t)r->y1);
  {
    const int32_t next_y1 = dvr2_delay_narrow(b);
    b = r4k_word_acc(r->y0);
    r->y1 = next_y1;
  }
  r->x0 = dvr2_delay_narrow(a);
  b = r4k_acc56(b - r4k_word_acc(r->y1));
  if (swapped) {
    dvr2_delay_y_write(state, r->r4, r->y1);
    r->r4 = dvr2_delay_step(r->r4, -1, DELAY_WORD_MASK);
  } else {
    dvr2_delay_y_write(state, r->r4, dvr2_delay_narrow(b));
    r->r4 = dvr2_delay_step(r->r4, -1, DELAY_WORD_MASK);
  }
  a = r4k_word_acc(dvr2_x_read(state, r->r0));
  r->r0 = dvr2_delay_step(r->r0, 1, DELAY_WORD_MASK);
  if (swapped) {
    dvr2_delay_y_write(state, r->r4, dvr2_delay_narrow(b));
    r->r4 = dvr2_delay_step(r->r4, -1, DELAY_WORD_MASK);
  } else {
    dvr2_delay_y_write(state, r->r4, r->y1);
    r->r4 = dvr2_delay_step(r->r4, -1, DELAY_WORD_MASK);
  }
  a = r4k_acc56(a + r4k_word_acc(r->x0));
  b = r4k_word_acc(dvr2_x_read(state, r->r0));
  r->r0 = dvr2_delay_step(r->r0, 1, DELAY_WORD_MASK);
  dvr2_x_write(state, r->r3, dvr2_delay_narrow(a));
  r->r3 = dvr2_delay_step(r->r3, 1, DELAY_WORD_MASK);
  b = r4k_acc56(b + r4k_word_acc(r->x0));
  a = r4k_word_acc(dvr2_x_read(state, r->r0));
  r->r0 = dvr2_delay_step(r->r0, 1, DELAY_WORD_MASK);
  a = r4k_acc56(a + r4k_word_acc(r->x0));
  dvr2_x_write(state, r->r3, dvr2_delay_narrow(b));
  r->r3 = dvr2_delay_step(r->r3, 1, DELAY_WORD_MASK);
  dvr2_x_write(state, r->r3, dvr2_delay_narrow(a));
  r->r3 = dvr2_delay_step(r->r3, 1, DELAY_WORD_MASK);
  *ap = a;
  *bp = b;
}

static inline void dvr2_delay(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r) {
  int64_t a;
  int64_t b = r->b;
  DELAY_CONDITIONS f;
  r->r2 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;
  r->r4 = dvr2_delay_step(r->r4, 1, DELAY_WORD_MASK);
  r->r5 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;
  r->r4 = dvr2_delay_step(r->r4, 1, DELAY_WORD_MASK);
  r->r1 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;
  r->r4 = dvr2_delay_step(r->r4, 1, DELAY_WORD_MASK);
  r->r7 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;
  r->r4 = dvr2_delay_step(r->r4, 1, DELAY_WORD_MASK);
  r->r3 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;
  r->r4 = dvr2_delay_step(r->r4, 1, DELAY_WORD_MASK);
  r->r0 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;
  r->r4 = dvr2_delay_step(r->r4, 1, DELAY_WORD_MASK);
  r->r4 = (uint32_t)dvr2_y_read(state, r->r4) & DELAY_WORD_MASK;

  /* P:0x53a..P:0x540: the first difference of the delay line, with a negative
   * difference clamped to zero. */
  r->x0 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_delay_step(r->r2, 1, DELAY_BLOCK_MASK);
  a = r4k_word_acc(dvr2_x_read(state, r->r2));
  f = dvr2_delay_flags_sub(a - r4k_word_acc(r->x0), r4k_word_acc(r->x0), a);
  a = r4k_acc56(a - r4k_word_acc(r->x0));
  if (dvr2_delay_is_mi(f)) {
    a = 0;
  }
  r->n5 = -5;
  dvr2_x_write(state, r->r2, dvr2_delay_narrow(a));
  r->r2 = dvr2_delay_step(r->r2, 1, DELAY_BLOCK_MASK);
  if (f.n) {
    /* P:0x542..P:0x54b: a negative difference takes the jpl fall through, so
     * reload the pair and store a r4k_word_acc correction instead. */
    a = 0;
    r->x0 = dvr2_x_read(state, r->r2);
    r->r2 = dvr2_delay_step(r->r2, 1, DELAY_BLOCK_MASK);
    r->y0 = 0x0b2d9d;
    b = r4k_mac(0, r->y0, r->x0);
    a = (int64_t)0x361963;
    b = r4k_acc56((b >> 1) + a);
    r->x1 = dvr2_x_read(state, r->r2);
    r->r2 = dvr2_delay_step(r->r2, -1, DELAY_BLOCK_MASK);
    a = r4k_word_acc(r4k_s24((uint32_t)((uint64_t)b & DELAY_WORD_MASK)));
    r->r2 = dvr2_delay_step(r->r2, -1, DELAY_BLOCK_MASK);
    dvr2_x_write(state, r->r2, r->x1);
    r->r2 = dvr2_delay_step(r->r2, 1, DELAY_BLOCK_MASK);
    dvr2_x_write(state, r->r2, r4k_s24((uint32_t)((uint64_t)(a >> 24) & DELAY_WORD_MASK)));
  }

  /* P:0x54c..P:0x550: skip the SR save unless the limit flag was raised.
   * SR.L is not in the register file, so P:0x54e is unreachable here. */

  /* One block runs the tap routine three times, at P:0x551, P:0x57d and
   * P:0x5a9; the third copy stores its two words at Y:(r4)- in the other
   * order. */
  dvr2_delay_tap(state, r, &a, &b, false);
  dvr2_delay_tap(state, r, &a, &b, false);
  dvr2_delay_tap(state, r, &a, &b, true);

  /* P:0x5d5: clear the limit flag. */
  r->a = a;
  r->b = b;
}

/* --- early reflections and diffusion ------------------------------------- */

enum {
  MIDDLE_WORD_MASK = 0xffffff,
  MIDDLE_BLOCK_4K = 0xfff,
  MIDDLE_BLOCK_16K = 0x3fff,
  MIDDLE_SR_C = 1u << 0,
  MIDDLE_SR_V = 1u << 1,
  MIDDLE_SR_Z = 1u << 2,
  MIDDLE_SR_N = 1u << 3
};

static inline int64_t dvr2_middle_macr(int64_t value, int32_t x, int32_t y) {
  return r4k_acc56(r4k_round_word(r4k_mac(value, x, y)) * R4K_ACC_STEP);
}

/* B1 as a shift count: the shifter uses bits 5..0 of the raw 24 bit field. */
static inline unsigned dvr2_middle_shift_count(int64_t value) {
  return ((uint32_t)((uint64_t)value >> 24) & MIDDLE_WORD_MASK) & 0x3f;
}

static inline int64_t dvr2_middle_shift_left(int64_t value, unsigned shift) {
  return r4k_acc56((int64_t)((uint64_t)value << shift));
}

/* A1 replaced by a 24 bit logical result: A2 and A0 keep their bits. */
static inline int64_t dvr2_middle_logic24(int64_t value, uint32_t mask) {
  const uint32_t high = ((uint32_t)((uint64_t)value >> 24) & MIDDLE_WORD_MASK) & mask;
  return (value & ~(int64_t)(MIDDLE_WORD_MASK * R4K_ACC_STEP)) | r4k_word_acc(r4k_s24(high));
}

/* The middle section's Rn + Nn: linear, or the modulo step of a 4K or 16K block. */
static inline uint32_t dvr2_middle_step(uint32_t address, int32_t n, uint32_t mask) {
  if (mask == MIDDLE_WORD_MASK) {
    return (address + (uint32_t)n) & MIDDLE_WORD_MASK;
  }
  return r4k_modulo_step(address, n, mask);
}

static inline void dvr2_middle_y_write(r4k_dvr2_state *state, uint32_t address, int32_t word) {
  if (address < R4K_DVR2_WORDS) {
    dvr2_y_put(state, address, word);
  }
}

/* SUB is the only flag writer this section reads back, through the TGT at
 * P:0x0389 and the IFLT and IFGE at P:0x0392..P:0x03b4. C is the carry out of
 * bit 56 of the unmasked result, as the arithmetic unit defines it. */
static inline void dvr2_middle_flags_sub(uint32_t *sr, int64_t result, int64_t source,
                                         int64_t destination) {
  const int64_t value = r4k_acc56(result);
  const bool sign_s = (source >> 55) & 1;
  const bool sign_d = (destination >> 55) & 1;
  const bool sign_r = (value >> 55) & 1;
  *sr &= ~(uint32_t)(MIDDLE_SR_C | MIDDLE_SR_V | MIDDLE_SR_Z | MIDDLE_SR_N);
  *sr |= (uint32_t)(((uint64_t)result >> 56) & 1) << 0;
  *sr |= (uint32_t)((sign_s ^ sign_d) & (sign_r ^ sign_d)) << 1;
  *sr |= (uint32_t)(value == 0) << 2;
  *sr |= (uint32_t)sign_r << 3;
}

static inline bool dvr2_middle_less(uint32_t sr) { return ((sr >> 3) ^ (sr >> 1)) & 1; }
static inline bool dvr2_middle_greater_or_equal(uint32_t sr) { return !dvr2_middle_less(sr); }
static inline bool dvr2_middle_greater_unsigned(uint32_t sr) {
  return (sr & (MIDDLE_SR_C | MIDDLE_SR_Z)) == 0;
}

/* The lattice half of the section, called once the front half has walked R0
 * through the descriptor table. */
static void dvr2_middle_lattice(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r);

static inline void dvr2_middle(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r,
                               bool low_resolution) {
  int32_t saved;
  /* C, V, Z and N never leave this function: every conditional below consumes
   * flags an earlier CMP or SUB in the same section produced. */
  uint32_t sr = 0;

  /* P:0x036f..P:0x0378: a five tap FIR that overwrites the X line R1 walks as it
   * goes, one cell behind the window it reads. */
  dvr2_x_write(state, r->r1, r4k_store24(r->b));
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  r->r3 = (uint32_t)dvr2_y_read(state, r->r6);
  r->x0 = r4k_store24(r->b);
  r->y0 = dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(0, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r1);
  r->y1 = dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y1, r->x1);
  dvr2_x_write(state, r->r1, r->x0);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  r->y0 = dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->x0 = dvr2_x_read(state, r->r1);
  r->y1 = dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  dvr2_x_write(state, r->r1, r->x1);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y1, r->x1);
  r->x0 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, -1, MIDDLE_WORD_MASK);
  r->y0 = dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y0, r->x0);
  dvr2_x_write(state, r->r1, r->x0);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  /* P:0x0379..P:0x0381: the tap returns to the line, A scales by eight, Y1 takes
   * the quantizer dvr2_middle_step and R5 the coefficient pointer. */
  r->n4 = 2;
  dvr2_x_write(state, r->r1, r4k_store24(r->a));
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_shift_left(r->a, 1);
  r->a = dvr2_middle_shift_left(r->a, 2);
  r->y1 = dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->r5 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  /* P:0x037e..P:0x0380: the static `jset #0,x:(r3)+,$05d6` is patched to
   * `move (r3)+,r3` plus a nop in both layouts, so the descriptor word is only
   * stepped over and the branch to the delay network never runs. The `andi
   * #$bf,ccr` before it clears the limit flag, which this section never tests. */
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  /* P:0x0381..P:0x038e: peak follower over |A| in X:0x0011. The TGT reloads the
   * meter gain only when the difference is positive, which holds the peak. */
  dvr2_x_write(state, r->r1, r4k_store24(r->a));
  r->a = r4k_acc56(r->a < 0 ? -r->a : r->a);
  r->y0 = dvr2_x_read(state, 0x11);
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->y0), r4k_word_acc(r->y0), r->a);
  r->b = r4k_word_acc(dvr2_y_read(state, 0x13));
  r->a = r4k_acc56(r->a - r4k_word_acc(r->y0));
  r->x0 = 0x7fffff;
  if (dvr2_middle_greater_unsigned(sr)) {
    r->b = r4k_word_acc(r->x0);
  }
  r->x0 = r4k_store24(r->a);
  saved = r4k_store24(r->b);
  r->b = r4k_word_acc(r->y0);
  r->y0 = saved;
  r->b = r4k_mac(r->b, r->y0, r->x0);
  r->a = r4k_word_acc(r4k_store24(r->b));
  dvr2_x_write(state, 0x11, r4k_store24(r->b));
  /* P:0x0390..P:0x03a4: four level quantizer. B counts how many of the
   * thresholds 0x400000, 0x200000, 0x100000 and 0x080000 the peak exceeds, A
   * shifts left by that count, masks to 12 bits, shifts back and is stored to
   * X:(R1+2). The stored value then reaches the diffusion passes through R1. */
  r->b = 0;
  r->x0 = 0x400000;
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->x0), r4k_word_acc(r->x0), r->a);
  r->x1 = 0x200000;
  if (dvr2_middle_less(sr)) {
    r->b = r4k_acc56(r->b + r4k_word_acc(r->y1));
  }
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->x1), r4k_word_acc(r->x1), r->a);
  r->y0 = 0x100000;
  if (dvr2_middle_less(sr)) {
    r->b = r4k_acc56(r->b + r4k_word_acc(r->y1));
  }
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->y0), r4k_word_acc(r->y0), r->a);
  r->a = r4k_word_acc(dvr2_x_read(state, r->r1));
  if (dvr2_middle_less(sr)) {
    r->b = r4k_acc56(r->b + r4k_word_acc(r->y1));
  }
  r->a = dvr2_middle_shift_left(r->a, dvr2_middle_shift_count(r->b));
  r->x0 = r4k_s24(0xfff000);
  r->a = dvr2_middle_logic24(r->a, (uint32_t)r->x0);
  r->y0 = 0x080000;
  r->a = r4k_acc56(r->a >> dvr2_middle_shift_count(r->b));
  dvr2_x_write(state, r->r1 + 2, r4k_store24(r->a));
  r->a = r4k_acc56(r->a < 0 ? -r->a : r->a);
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->y0), r4k_word_acc(r->y0), r->a);
  if (dvr2_middle_less(sr)) {
    r->b = r4k_acc56(r->b + r4k_word_acc(r->y1));
  }
  r->a = r4k_word_acc(dvr2_x_read(state, low_resolution ? r->r1 + 2 : r->r1));
  r->r0 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->a = r4k_acc56(r->a >> 2);
  dvr2_x_write(state, r->r1, r4k_store24(r->a));
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  /* P:0x03a5..P:0x03b6: two four tap diffusion passes, one in A and one in B.
   * Coefficients stream from Y:(R5), state lives in X:(R1), X:(R2) and X:(R3),
   * and each pass ends in a sign clamp: the IFGE and IFLT adds only run when an
   * earlier subtraction has not already settled the sum in range. */
  dvr2_x_write(state, r->r1, r4k_store24(r->b));
  r->r1 = dvr2_middle_step(r->r1, -1, MIDDLE_WORD_MASK);
  r->a = r4k_word_acc(dvr2_y_read(state, r->r5));
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->x0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_acc56(r->a + r4k_word_acc(r->x0));
  r->x0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->x0), r4k_word_acc(r->x0), r->a);
  r->x0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  if (dvr2_middle_greater_or_equal(sr)) {
    r->a = r4k_acc56(r->a - r4k_word_acc(r->x0));
  }
  r->x1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, -r->n5, MIDDLE_WORD_MASK);
  r->b = r->a;
  dvr2_middle_y_write(state, r->r5, r4k_store24(r->a));
  r->r5 = dvr2_middle_step(r->r5, r->n5, MIDDLE_WORD_MASK);
  r->r3 = (uint32_t)r4k_store24(r->a);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_acc56(r->a - r4k_word_acc(r->x1));
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_WORD_MASK);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_middle_flags_sub(&sr, r->a - r4k_word_acc(r->y0), r4k_word_acc(r->y0), r->a);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  if (dvr2_middle_less(sr)) {
    r->a = r4k_acc56(r->a + r4k_word_acc(r->x0));
  }
  r->b = r4k_acc56(r->b - r4k_word_acc(r->y1));
  dvr2_x_write(state, r->r3, r->x1);
  dvr2_middle_flags_sub(&sr, r->b - r4k_word_acc(r->y0), r4k_word_acc(r->y0), r->b);
  r->y1 = dvr2_x_read(state, 0x0f);
  if (dvr2_middle_less(sr)) {
    r->b = r4k_acc56(r->b + r4k_word_acc(r->x0));
  }
  r->r2 = (uint32_t)r4k_store24(r->a);
  r->r3 = (uint32_t)r4k_store24(r->b);
  r->x0 = dvr2_x_read(state, 0x0e);
  /* P:0x03b9..P:0x03c7: each of the two taps at X:0x000e and X:0x000f takes a two
   * tap sum, one in B and one in A, and each sum is written back into the Y:(R5)
   * stream, which the next frame reads as state. */
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, -r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->b = r4k_mac(r->b, -r->y1, r->y0);
  r->y0 = dvr2_x_read(state, r->r2);
  r->r1 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->m1 = 0xfff;
  r->x1 = r4k_store24(r->b);
  dvr2_middle_y_write(state, r->r5, r->x1);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(0, -r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, -r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->b = r4k_mac(r->b, -r->y1, r->y0);
  r->y0 = dvr2_x_read(state, r->r3);
  r->r3 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, -1, MIDDLE_WORD_MASK);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_BLOCK_4K);
  r->x1 = r4k_store24(r->b);
  dvr2_middle_y_write(state, r->r5, r->x1);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, -r->x1, r->y0);
  dvr2_middle_y_write(state, r->r4, (int32_t)r->r1);
  r->r4 = dvr2_middle_step(r->r4, r->n4, MIDDLE_WORD_MASK);
  /* P:0x03c8..P:0x03f1: the X:(R0+4..7) cells refill from the X:(R1+N1) window
   * after two more coefficient passes, and R1, R2, N1 and N2 reload from the
   * Y:(R3) stream. R0 walks the descriptor table and R2 is a clone of R1 under
   * the same modulo. */
  r->n1 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r0 + 4, r4k_store24(r->a));
  dvr2_x_write(state, r->r1, r4k_store24(r->a));
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_4K));
  r->n1 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r0 + 5, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_4K));
  r->n1 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  r->n2 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r0 + 6, r->x0);
  r->r5 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->m2 = r->m1;
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_4K);
  r->r2 = r->r1;
  r->n1 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_4K);
  r->n2 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  r->x1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->x0 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_4K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->n1 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  r->b = r4k_word_acc(r->x0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  saved = r4k_store24(r->a);
  r->a = r4k_mac(r->a, -r->y0, r->x0);
  r->y0 = saved;
  r->b = dvr2_middle_macr(r->b, r->y1, r->y0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_logic24(r->b, (uint32_t)r->x1);
  r->a = dvr2_middle_macr(r->a, -r->y1, r->y0);
  r->x0 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_4K);
  r->y0 = dvr2_y_read(state, r->r5);
  saved = r4k_store24(r->b);
  r->b = r4k_mac(r->b, -r->y0, r->x0);
  r->y0 = saved;
  dvr2_x_write(state, r->r1, r4k_store24(r->a));
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_BLOCK_4K);
  r->a = r4k_word_acc(r->x0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y1, r->y0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_logic24(r->a, (uint32_t)r->x1);
  r->b = dvr2_middle_macr(r->b, -r->y1, r->y0);
  r->x0 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_4K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->n1 = dvr2_y_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_WORD_MASK);
  saved = r4k_store24(r->a);
  r->a = r4k_mac(r->a, -r->y0, r->x0);
  r->y0 = saved;
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_4K);
  r->b = r4k_word_acc(r->x0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y1, r->y0);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_acc56(-r->b);
  r->a = dvr2_middle_macr(r->a, -r->y1, r->y0);
  r->b = dvr2_middle_logic24(r->b, (uint32_t)r->x1);
  dvr2_x_write(state, r->r1, r4k_store24(r->a));
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_BLOCK_4K);
  r->n2 = 2;
  dvr2_x_write(state, r->r0 + 7, r4k_store24(r->b));
  r->x0 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_4K);
  dvr2_middle_y_write(state, r->r7, r->x0);
  dvr2_x_write(state, r->r1, r4k_store24(r->b));
  dvr2_middle_lattice(state, r);
}

static void dvr2_middle_lattice(r4k_dvr2_state *state, r4k_dvr2_late_registers *restrict r) {
  int32_t saved;
  /* The lattice phases restart the flags: their first test follows a CMP of
   * their own, as the firmware's does. */
  uint32_t sr = 0;

  /* P:0x03f2..P:0x0402: lattice prologue. R1 and R2 take the two ring buffers
   * from the Y:(R4) bank, M1, M2 and M3 go to 0x3fff, and the tap offsets N1,
   * N2 and N3 come from the descriptor table at X:(R0). */
  r->r1 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->m1 = 0x3fff;
  r->r0 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, -1, MIDDLE_WORD_MASK);
  r->m3 = r->m1;
  r->m2 = r->m1;
  r->r1 = dvr2_middle_step(r->r1, -1, MIDDLE_BLOCK_16K);
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  dvr2_middle_y_write(state, r->r4, (int32_t)r->r1);
  r->r4 = dvr2_middle_step(r->r4, r->n4, MIDDLE_WORD_MASK);
  r->n7 = (int32_t)r->r1;
  r->r2 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->y1 = r->x1;
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K);
  r->a = r4k_word_acc(dvr2_x_read(state, r->r1));
  r->r1 = dvr2_middle_step(r->r1, -r->n1, MIDDLE_BLOCK_16K);
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->x0 = dvr2_x_read(state, r->r2);
  /* P:0x0403..P:0x0411: one lattice phase. A accumulates four taps from the R2
   * cursor and its N2 offset tap, and B takes three successive two tap sums, each
   * stored into the R2 ring. The last sum then takes Y:(R7) as a coefficient,
   * subtracts A, is masked by Y1 and lands in the R1 ring. */
  saved = r->x0;
  r->x0 = r4k_store24(r->a);
  r->a = r4k_word_acc(saved);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->x1, r->y0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  dvr2_x_write(state, r->r2, r->x0);
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->x1, r->y0);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = r4k_word_acc(dvr2_y_read(state, r->r7));
  dvr2_middle_flags_sub(&sr, r->b - r->a, r->a, r->b);
  r->b = r4k_acc56(r->b - r->a);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = dvr2_middle_logic24(r->b, (uint32_t)r->y1);
  r->x0 = dvr2_x_read(state, r->r2);
  dvr2_x_write(state, r->r1, r4k_store24(r->b));
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K);
  /* P:0x0412..P:0x0424: the next phase, with A restarted from X:(R1) and R1
   * advanced by N1 after the first tap pair. */
  r->a = r4k_word_acc(dvr2_x_read(state, r->r1));
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  saved = r->x0;
  r->x0 = r4k_store24(r->a);
  r->a = r4k_word_acc(saved);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->x1, r->y0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K);
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  dvr2_x_write(state, r->r2, r->x0);
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->x1, r->y0);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = r4k_word_acc(dvr2_y_read(state, r->r7));
  dvr2_middle_flags_sub(&sr, r->b - r->a, r->a, r->b);
  r->b = r4k_acc56(r->b - r->a);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = dvr2_middle_logic24(r->b, (uint32_t)r->y1);
  r->x0 = dvr2_x_read(state, r->r2);
  r->n5 = (int32_t)r->r1;
  dvr2_x_write(state, r->r1, r4k_store24(r->b));
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K);
  r->a = r4k_word_acc(dvr2_x_read(state, r->r1));
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  saved = r->x0;
  r->x0 = r4k_store24(r->a);
  r->a = r4k_word_acc(saved);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->x1, r->y0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->r1 = dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K);
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  dvr2_x_write(state, r->r2, r->x0);
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->x1, r->y0);
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = r4k_mac(0, r->x1, r->y0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->x1, r->y0);
  dvr2_x_write(state, r->r2, r4k_store24(r->b));
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->b = r4k_word_acc(dvr2_y_read(state, r->r7));
  dvr2_middle_flags_sub(&sr, r->b - r->a, r->a, r->b);
  r->b = r4k_acc56(r->b - r->a);
  r->r3 = (uint32_t)r->n7;
  r->b = dvr2_middle_logic24(r->b, (uint32_t)r->y1);
  r->r2 = (uint32_t)r->n5;
  /* P:0x0438..P:0x045e: four tap phases over the R2 and R3 taps, each keeping
   * one output in A and the next in B and writing the pair to X:(R7)+. */
  r->n2 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->n3 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->r7 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r1, r4k_store24(r->b));
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n2 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n3 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r7, r4k_store24(r->a));
  r->r7 = dvr2_middle_step(r->r7, 1, MIDDLE_WORD_MASK);
  r->a = 0;
  r->b = r4k_mac(r->b, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r7, r4k_store24(r->b));
  r->r7 = dvr2_middle_step(r->r7, 1, MIDDLE_WORD_MASK);
  r->b = 0;
  r->a = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n2 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n3 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r7, r4k_store24(r->a));
  r->r7 = dvr2_middle_step(r->r7, 1, MIDDLE_WORD_MASK);
  r->a = 0;
  r->b = r4k_mac(r->b, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  /* P:0x045f..P:0x0484: the last two phases, then the A/B pair and the R1 tap
   * are written to X:(R3)- and R0 and R7 reload from the Y:(R4) bank for the
   * delay network that follows. */
  r->n1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n2 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r7, r4k_store24(r->b));
  r->r7 = dvr2_middle_step(r->r7, 1, MIDDLE_WORD_MASK);
  r->b = 0;
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, -1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->n3 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r1);
  r->r1 = dvr2_middle_step(r->r1, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r2);
  r->r2 = dvr2_middle_step(r->r2, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r7, r4k_store24(r->a));
  r->a = 0;
  r->b = r4k_mac(r->b, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->x1 = dvr2_x_read(state, r->r3);
  r->r3 = dvr2_middle_step(r->r3, 1, MIDDLE_BLOCK_16K);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r1, r->n1, MIDDLE_BLOCK_16K));
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(0, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r2, r->n2, MIDDLE_BLOCK_16K));
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = r4k_mac(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, dvr2_middle_step(r->r3, r->n3, MIDDLE_BLOCK_16K));
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y0, r->x0);
  r->r0 = r->r7;
  r->x1 = r4k_store24(r->b);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  saved = r4k_store24(r->a);
  r->a = r4k_mac(0, r->y1, r->x1);
  r->x0 = saved;
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->r3 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y0, r->x0);
  r->x0 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, -1, MIDDLE_WORD_MASK);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = r4k_mac(0, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, -1, MIDDLE_WORD_MASK);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->b = dvr2_middle_macr(r->b, r->y1, r->x1);
  r->x0 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, -1, MIDDLE_WORD_MASK);
  r->y0 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  dvr2_x_write(state, r->r3, r4k_store24(r->a));
  r->r3 = dvr2_middle_step(r->r3, -1, MIDDLE_BLOCK_16K);
  dvr2_x_write(state, r->r3, r4k_store24(r->b));
  r->r3 = dvr2_middle_step(r->r3, -1, MIDDLE_BLOCK_16K);
  r->a = r4k_mac(0, r->y0, r->x0);
  r->x1 = dvr2_x_read(state, r->r0);
  r->r0 = dvr2_middle_step(r->r0, -1, MIDDLE_WORD_MASK);
  r->y1 = dvr2_y_read(state, r->r5);
  r->r5 = dvr2_middle_step(r->r5, 1, MIDDLE_WORD_MASK);
  r->a = dvr2_middle_macr(r->a, r->y1, r->x1);
  r->x1 = dvr2_x_read(state, r->r0);
  dvr2_x_write(state, r->r3, r4k_store24(r->a));
  r->r3 = dvr2_middle_step(r->r3, -1, MIDDLE_BLOCK_16K);
  dvr2_x_write(state, r->r3, r->x1);
  r->r0 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, 1, MIDDLE_WORD_MASK);
  r->r7 = (uint32_t)dvr2_y_read(state, r->r4);
  r->r4 = dvr2_middle_step(r->r4, -1, MIDDLE_WORD_MASK);
  r->m0 = 0xfff;
}

/* --- wet engine ---------------------------------------------------------- */

static uint32_t dvr2_wet_frame_step(uint32_t address, unsigned increment) {
  return (address & ~63u) | ((address + increment) & 63);
}

static uint32_t dvr2_wet_modulo_next(uint32_t address, uint32_t mask) {
  if (mask >= 0xffffff) {
    return (address + 1) & 0xffffff;
  }
  uint32_t block = 1;
  while (block <= mask) {
    block *= 2;
  }
  const uint32_t base = address & ~(block - 1);
  return address >= base + mask ? base : address + 1;
}

static void dvr2_wet_start_group(r4k_dvr2_state *state) {
  const uint32_t cursor = (uint32_t)dvr2_x_word(state, 0xd) & 0xffffff;
  const int32_t delay = dvr2_x_read(state, cursor);
  dvr2_x_put(state, 0xe, delay);
  dvr2_x_put(state, 0xf, r4k_store24(((int64_t)dvr2_y_word(state, 0x11) - delay) * R4K_ACC_STEP));
  if (delay != 0) {
    dvr2_x_put(state, 0xd, (int32_t)((cursor + 1) & 0xffffff));
  }
}

static void dvr2_wet_finish_group(r4k_dvr2_state *state) {
  uint32_t cursor = (uint32_t)dvr2_x_word(state, 0x59) & 0xffffff;
  for (unsigned i = 0; i < 2; ++i) {
    if (cursor < R4K_DVR2_WORDS) {
      dvr2_y_put(state, cursor,
                 r4k_job_smooth(dvr2_y_word(state, cursor), dvr2_x_word(state, cursor),
                                dvr2_x_word(state, 0x5a), dvr2_x_word(state, 0x5b)));
    }
    cursor = dvr2_wet_modulo_next(cursor, (uint32_t)dvr2_x_word(state, 0x58) & 0xffffff);
  }
  dvr2_x_put(state, 0x59, (int32_t)cursor);
  if (dvr2_x_word(state, 8) != 0) {
    return;
  }
  cursor = (uint32_t)dvr2_y_word(state, 9) & 0xffffff;
  for (unsigned i = 0; i < 5; ++i) {
    if (cursor < R4K_DVR2_WORDS - 25) {
      dvr2_y_put(state, cursor + 25,
                 r4k_job_smooth(dvr2_y_word(state, cursor + 25), dvr2_x_word(state, cursor),
                                dvr2_x_word(state, 6), dvr2_x_word(state, 7)));
    }
    cursor = dvr2_wet_modulo_next(cursor, (uint32_t)dvr2_y_word(state, 8) & 0xffffff);
  }
  dvr2_y_put(state, 9, (int32_t)cursor);
}

static unsigned dvr2_wet_position(int32_t value, unsigned base, unsigned count) {
  const unsigned index = (unsigned)value - base;
  return index < count ? index : 0;
}

/* The tap count a ring FIR may use: the room response the larger rate class
 * loaded, the ring size, and the response length all bound it. */
static unsigned dvr2_wet_taps(unsigned words, unsigned size) { return words < size ? words : size; }

static int32_t dvr2_wet_mid(const r4k_dvr2_state *state, uint32_t at) {
  return (dvr2_x_word(state, at) + dvr2_x_word(state, at + 1)) >> 1;
}

static int64_t dvr2_wet_decimate(r4k_dvr2_state *state) {
  enum { BASE = 0x100, SIZE = 200 };
  /* dvr2_wet_position keeps the index inside the ring, so the ring is X:0x100
   * through X:0x1c7 and an index of it, never a translated address. */
  int32_t *ring = state->x_decimator;
  const uint32_t at = (uint32_t)dvr2_x_word(state, 2);
  unsigned index = dvr2_wet_position(dvr2_x_word(state, 0x16), BASE, SIZE);
  for (unsigned phase = 0; phase < 2; ++phase) {
    const int32_t sample = dvr2_wet_mid(state, dvr2_wet_frame_step(at, 8 * phase));
    ring[index] = sample;
    dvr2_y_put(state, 0xc + phase, sample);
    index = r4k_ring_previous(index, SIZE);
  }
  dvr2_x_put(state, 2, (int32_t)dvr2_wet_frame_step(at, 16));
  dvr2_x_put(state, 0x16, (int32_t)(BASE + index));
  int64_t sum = 0;
  /* A copied state can carry a count from another instance; never index past
   * the room response the larger rate class loads. */
  const unsigned words = state->impulse_words;
  const unsigned count =
      dvr2_wet_taps(words < R4K_DVR2_IMPULSE_WORDS ? words : R4K_DVR2_IMPULSE_WORDS, SIZE);
  for (unsigned i = 0; i < count; ++i) {
    index = r4k_ring_next(index, SIZE);
    sum += 2 * (int64_t)ring[index] * state->impulse[i];
  }
  return sum;
}

static void dvr2_wet_interpolate(r4k_dvr2_state *state, unsigned channel, int32_t wet,
                                 int64_t result[2]) {
  enum { SIZE = 100 };
  const unsigned base = 0x280 + 0x80 * channel;
  /* As in the decimator: the position stays inside the ring, so the ring is
   * Y:0x280 or Y:0x300 and an index of it. */
  int32_t *ring = channel == 0 ? state->y_interp_left : state->y_interp_right;
  unsigned index = dvr2_wet_position(dvr2_x_word(state, 0x17 + channel), base, SIZE);
  ring[index] = wet;
  dvr2_x_put(state, 0x17 + channel, (int32_t)(base + r4k_ring_previous(index, SIZE)));
  int64_t a = 0, b = 0;
  const unsigned words = state->impulse_words;
  const unsigned count =
      dvr2_wet_taps(words < R4K_DVR2_IMPULSE_WORDS ? words : R4K_DVR2_IMPULSE_WORDS, 2 * SIZE) / 2;
  for (unsigned i = 0; i < count; ++i) {
    const int32_t sample = ring[index];
    a += 2 * (int64_t)sample * state->impulse[2 * i];
    b += 2 * (int64_t)sample * state->impulse[2 * i + 1];
    index = r4k_ring_next(index, SIZE);
  }
  result[0] = 2 * a;
  result[1] = 2 * b;
}

static int32_t dvr2_wet_blend(int32_t wet, int32_t dry, int32_t wet_gain, int32_t dry_gain) {
  return r4k_round_store24(-2 * ((int64_t)wet * wet_gain + (int64_t)dry * dry_gain));
}

static void dvr2_wet_output_sample(r4k_dvr2_state *state, const r4k_dvr2_late_registers *r) {
  const uint32_t at = (uint32_t)dvr2_x_word(state, 3);
  const int32_t left = dvr2_x_word(state, r->r0);
  const int32_t right = dvr2_x_word(state, r->r0 + 1);
  const int32_t wet_dry = dvr2_y_word(state, 0xc);
  const int32_t wet_gain = dvr2_y_word(state, r->r4);
  const int32_t dry_gain = dvr2_y_word(state, r->r4 + 1);
  dvr2_x_put(state, at, dvr2_wet_blend(left, wet_dry, wet_gain, dry_gain));
  dvr2_x_put(state, at + 1, dvr2_wet_blend(right, wet_dry, wet_gain, dry_gain));
  dvr2_x_put(state, 3, (int32_t)dvr2_wet_frame_step(at, 8));
  dvr2_x_put(state, 9, dvr2_x_word(state, 9) & ~1);
}

static void dvr2_wet_output_pair(r4k_dvr2_state *state, const r4k_dvr2_late_registers *r,
                                 bool second) {
  const uint32_t at = (uint32_t)dvr2_x_word(state, 3) - (second ? 1 : 0);
  for (unsigned channel = 0; channel < 2; ++channel) {
    int64_t resampled[2];
    dvr2_wet_interpolate(state, channel, dvr2_x_word(state, r->r0 + channel), resampled);
    for (unsigned phase = 0; phase < 2; ++phase) {
      const uint32_t dst = dvr2_wet_frame_step(at, 8 * phase) + channel;
      dvr2_x_put(state, dst,
                 dvr2_wet_blend(r4k_store24(resampled[phase]), dvr2_y_word(state, 0xc + phase),
                                dvr2_y_word(state, 0x401), dvr2_y_word(state, 0x402)));
    }
  }
  dvr2_x_put(state, 3, (int32_t)dvr2_wet_frame_step(at, second ? 16 : 17));
}

static void dvr2_wet_drive(r4k_dvr2_state *state, int32_t sample) {
  dvr2_y_put(state, 0xa, r4k_store24(-2 * (int64_t)sample * dvr2_y_word(state, 0x400)));
}

static void dvr2_wet_tank_frame(r4k_dvr2_state *state, r4k_dvr2_late_registers *r,
                                bool low_resolution) {
  r->m0 = r->m1 = r->m2 = r->m3 = r->m4 = r->m5 = r->m6 = r->m7 = 0xffffff;
  r4k_dvr2_tank_prologue_regs(state, r, low_resolution);
  r4k_dvr2_tank_lattice(state, r);
  dvr2_middle(state, r, low_resolution);
  dvr2_late_filters(state, r, low_resolution);
  dvr2_delay(state, r);
  dvr2_late_output(state, r);
}

static void dvr2_wet_block(r4k_dvr2_state *state) {
  const bool low_resolution = state->x_control[0x0a] != 0;
  const bool dual = (state->x_control[0x10] & 1) != 0;
  for (unsigned group = 0; group < 2; ++group) {
    dvr2_wet_start_group(state);
    for (unsigned frame = 0; frame < (dual ? 2u : 4u); ++frame) {
      int32_t sample;
      if (dual) {
        sample = r4k_store24(dvr2_wet_decimate(state));
      } else {
        const uint32_t at = (uint32_t)dvr2_x_word(state, 2);
        sample = dvr2_wet_mid(state, at);
        dvr2_y_put(state, 0xc, dvr2_x_word(state, at));
        dvr2_x_put(state, 2, (int32_t)dvr2_wet_frame_step(at, 8));
      }
      dvr2_wet_drive(state, sample);
      r4k_dvr2_late_registers regs = {.r6 = 0x43};
      dvr2_wet_tank_frame(state, &regs, low_resolution);
      if (dual) {
        dvr2_wet_output_pair(state, &regs, frame != 0);
      } else {
        dvr2_wet_output_sample(state, &regs);
      }
    }
    dvr2_wet_finish_group(state);
  }
}

void r4k_dvr2_audio_block(r4k_dvr2_state *state, const int32_t input[2 * R4K_CHUNK_FRAMES],
                          int32_t output[4 * R4K_CHUNK_FRAMES]) {
  r4k_dvr2_input(state, input, output);
  for (unsigned i = 0; i < 2 * R4K_CHUNK_FRAMES; ++i) {
    output[2 * R4K_CHUNK_FRAMES + i] = dvr2_y_word(state, 0x444 + i);
  }
  state->x_control[0x02] = 0x740;
  state->x_control[0x03] = 0x700;
  dvr2_wet_block(state);
  r4k_dvr2_output(state);
  r4k_dvr2_status(state);
}

/* --- front end, mixer and status ----------------------------------------- */

enum {
  WET_BLOCK = 0x740,
  MIX_BLOCK = 0x700,
  DRY_BLOCK = 0x409,
  DC_COEFFICIENT = 0x05,
  DC_HISTORY = 0x781,
  ROTATION = 0x428,
  INPUT_GAIN = 0x420,
  MIX_GAIN = 0x422,
  OUTPUT_GAIN = 0x42a,
  WET_PEAK = 0x440,
  MIX_PEAK = 0x442,
  WORD_MASK = 0xffffff,
};

static int64_t dvr2_core_long_word(const r4k_dvr2_state *state, unsigned address) {
  return (int64_t)r4k_s24((uint32_t)dvr2_x_word(state, address)) * R4K_ACC_STEP +
         (int64_t)((uint32_t)dvr2_y_word(state, address) & WORD_MASK);
}

static void dvr2_core_set_long_word(r4k_dvr2_state *state, unsigned address, int64_t value) {
  dvr2_x_put(state, address, (int32_t)r4k_floor_step24(value));
  dvr2_y_put(state, address, (int32_t)((uint64_t)value & (R4K_ACC_STEP - 1)));
}

/* MAXM keeps the larger magnitude, ties go to the new sample. */
static int32_t dvr2_core_peak_follow(int32_t live, int32_t sample) {
  const int64_t candidate = r4k_s24((uint32_t)sample);
  const int64_t current = r4k_s24((uint32_t)live);
  const int64_t candidate_magnitude = candidate < 0 ? -candidate : candidate;
  const int64_t current_magnitude = current < 0 ? -current : current;
  return candidate_magnitude >= current_magnitude ? (int32_t)candidate : (int32_t)current;
}

/* P:0x0164..P:0x0876, the overlay's own boot: it zeroes the banks it owns,
 * runs the audio state init at P:0x081a, then writes the mixer target bank, the
 * modulation seeds and the pointer words below. It also copies a
 * program-resident impulse table into Y:0x153 and X:0x1c8, which
 * r4k_dvr2_params_configure replaces. */
void r4k_dvr2_reset(r4k_dvr2_state *state) {
  if (state == NULL) {
    return;
  }
  memset(state, 0, sizeof *state);
  state->x_control[0x02] = WET_BLOCK;
  state->x_control[0x03] = MIX_BLOCK;
  state->x_control[0x06] = 0x066666;
  state->x_control[0x07] = 0x140000;
  state->x_control[0x0d] = 0x1a17ff;
  state->x_control[0x16] = 0x100;
  state->x_control[0x17] = 0x280;
  state->x_control[0x18] = 0x300;
  state->x_control[0x19] = -1;
  state->x_control[0x1a] = 0x5101;
  state->x_control[0x1e] = DRY_BLOCK;
  state->x_control[0x1f] = INPUT_GAIN;
  state->x_smoothing[0x00] = 4;
  state->x_smoothing[0x01] = 0x400;
  state->x_tank_scratch[0x08] = 0x3039; /* X:0xf0 */
  state->x_tank_scratch[0x09] = 0x5ba0;
  state->x_tank_scratch[0x0a] = 0x8707;
  state->x_tank_scratch[0x0b] = 0xb26e;
  state->x_job[0x00] = 0x00bac7;
  state->x_job[0x01] = -0x540000;
  state->x_job[0x03] = 0x1234;
  state->y_control[DC_COEFFICIENT] = -0x894;
  state->y_control[0x08] = 0x18;
  state->y_control[0x09] = 0x620;
  state->y_control[0x11] = -0x800000;
  state->y_tank[0x0e6 - 0x057] = 0x180000;
  state->y_tank[0x0e7 - 0x057] = 1;
  state->y_tank[0x0e8 - 0x057] = 0x190000;
  state->y_tank[0x0e9 - 0x057] = 0x10000;
  state->y_tank[0x0eb - 0x057] = 0x180000;
  state->y_status[0x454 - 0x444] = 0x0b2d9d;
  state->y_status[0x455 - 0x444] = 0x361963;
  // cppcheck-suppress duplicateExpression -- group base spelled as address
  state->y_filter_state[0x607 - 0x607] = 0x0b2d9d;
  state->y_filter_state[0x608 - 0x607] = 0x361963;
  /* P:0x0851: four rotation gains start at full scale and ramp into the live
   * bank at Y:0x428. The preset and the host trims replace them; 0x436 and 0x437
   * are never written again. */
  for (unsigned i = 0; i < 4; ++i) {
    state->y_mixer[0x438 - 0x420 + i] = 0x800000;
  }
}

void r4k_dvr2_output_read(const r4k_dvr2_state *state,
                          int32_t output[R4K_CHANNELS * R4K_CHUNK_FRAMES]) {
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      output[channel * R4K_CHUNK_FRAMES + frame] =
          dvr2_x_word(state, MIX_BLOCK + 8 * frame + channel);
    }
  }
}

void r4k_dvr2_input(r4k_dvr2_state *state, const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS],
                    int32_t output[R4K_CHANNELS * R4K_CHUNK_FRAMES]) {
  r4k_dvr2_output_read(state, output);
  r4k_input_dc_state dc = {.history = {dvr2_core_long_word(state, DC_HISTORY),
                                       dvr2_core_long_word(state, DC_HISTORY + 1)}};
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    int32_t filtered[2];
    r4k_input_dc_process(&dc, dvr2_y_word(state, DC_COEFFICIENT), &input[frame * R4K_CHANNELS],
                         filtered);
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      dvr2_x_put(state, WET_BLOCK + 8 * frame + channel, filtered[channel]);
    }
  }
  dvr2_core_set_long_word(state, DC_HISTORY, dc.history[0]);
  dvr2_core_set_long_word(state, DC_HISTORY + 1, dc.history[1]);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned address = WET_BLOCK + 8 * frame + channel;
      const int64_t sample = r4k_s24((uint32_t)dvr2_x_word(state, address));
      const int64_t coefficient = r4k_s24((uint32_t)dvr2_y_word(state, ROTATION + channel));
      const int32_t rotated = r4k_round_store24(sample * R4K_ACC_STEP + 2 * coefficient * sample);
      dvr2_x_put(state, address, rotated);
      dvr2_x_put(state, DRY_BLOCK + 2 * frame + channel, rotated);
      dvr2_y_put(state, WET_PEAK + channel,
                 dvr2_core_peak_follow(dvr2_y_word(state, WET_PEAK + channel), rotated));
    }
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned address = WET_BLOCK + 8 * frame + channel;
      const int64_t sample = r4k_s24((uint32_t)dvr2_x_word(state, address));
      const int64_t gain = r4k_s24((uint32_t)dvr2_y_word(state, INPUT_GAIN + channel));
      dvr2_x_put(state, address, r4k_round_store24(-2 * gain * sample));
    }
  }
}

void r4k_dvr2_output(r4k_dvr2_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned address = MIX_BLOCK + 8 * frame + channel;
      const int64_t wet_gain = r4k_s24((uint32_t)dvr2_y_word(state, MIX_GAIN + 2 * channel));
      const int64_t dry_gain = r4k_s24((uint32_t)dvr2_y_word(state, MIX_GAIN + 2 * channel + 1));
      const int64_t wet = r4k_s24((uint32_t)dvr2_x_word(state, address));
      const int64_t dry = r4k_s24((uint32_t)dvr2_x_word(state, DRY_BLOCK + 2 * frame + channel));
      const int32_t mixed = r4k_round_store24(-2 * (wet_gain * wet + dry_gain * dry));
      dvr2_x_put(state, address, mixed);
      dvr2_y_put(state, MIX_PEAK + channel,
                 dvr2_core_peak_follow(dvr2_y_word(state, MIX_PEAK + channel), mixed));
    }
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned address = MIX_BLOCK + 8 * frame + channel;
      const int64_t sample = r4k_s24((uint32_t)dvr2_x_word(state, address));
      const int64_t gain = r4k_s24((uint32_t)dvr2_y_word(state, OUTPUT_GAIN + channel));
      dvr2_y_put(state, 0x458 + 2 * frame + channel, (int32_t)sample);
      dvr2_x_put(state, address, r4k_round_store24(sample * R4K_ACC_STEP + 2 * gain * sample));
    }
  }
}

static int64_t dvr2_core_status_phase(r4k_dvr2_state *state, unsigned channel,
                                      int32_t coefficient) {
  const unsigned pos = 0x407 + channel;
  const int32_t old = r4k_s24((uint32_t)dvr2_x_word(state, pos));
  const int64_t bias = (uint32_t)dvr2_y_word(state, 0x455) & WORD_MASK;
  const int64_t next = (int64_t)old * coefficient + bias;
  const int32_t phase = r4k_s24((uint32_t)next);
  dvr2_x_put(state, pos, phase);
  return ((int64_t)phase - old) * (R4K_ACC_STEP / 2);
}

void r4k_dvr2_status(r4k_dvr2_state *state) {
  const int32_t input_gain = r4k_s24((uint32_t)dvr2_y_word(state, 0x42c));
  const int32_t feedback = r4k_s24((uint32_t)dvr2_y_word(state, 0x454));
  const int32_t modulation[] = {r4k_s24((uint32_t)dvr2_y_word(state, 0x457)),
                                r4k_s24((uint32_t)dvr2_y_word(state, 0x456))};
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned src = 0x458 + 2 * frame + channel;
      const int32_t initial =
          r4k_round_store24(-2 * (int64_t)input_gain * r4k_s24((uint32_t)dvr2_y_word(state, src)));
      const int64_t noise = dvr2_core_status_phase(state, channel, feedback);
      const int32_t noise_high = (int32_t)r4k_floor_step24(noise);
      const int64_t sample =
          (int64_t)initial * R4K_ACC_STEP + 2 * (int64_t)modulation[channel] * noise_high;
      dvr2_y_put(state, 0x444 + frame + 8 * channel,
                 (int32_t)r4k_floor_step24(r4k_limit48(sample)));
    }
  }
  uint32_t cursor = 0x420u | ((uint32_t)dvr2_x_word(state, 0x1f) & 15u);
  for (unsigned i = 0; i < 4; ++i) {
    dvr2_y_put(state, cursor,
               r4k_job_smooth(dvr2_y_word(state, cursor), dvr2_y_word(state, cursor + 16),
                              dvr2_x_word(state, 0x405), dvr2_x_word(state, 0x406)));
    cursor = 0x420u | ((cursor + 1) & 15u);
  }
  dvr2_x_put(state, 0x1f, (int32_t)cursor);
}

/* --- configuration, processing and initialization ------------------------ */

/* The spans name where each staged run lands in the state. state_init writes
 * all of them; a changed config writes only the words it moved, so the delay
 * pointers and tank accumulators the engine keeps in the same groups survive. */
static void dvr2_config_word(r4k_dvr2_state *state, const r4k_dvr2_coef_span *span, unsigned offset,
                             int32_t word) {
  if (span->y) {
    dvr2_y_put(state, (uint32_t)span->address + offset, word);
  } else {
    dvr2_x_put(state, (uint32_t)span->address + offset, word);
  }
}

static void dvr2_config_apply(r4k_dvr2_state *state, const r4k_dvr2_config *config) {
  for (unsigned i = 0; i < R4K_DVR2_COEF_SPANS; ++i) {
    const r4k_dvr2_coef_span *span = &r4k_dvr2_coef_spans[i];
    for (unsigned k = 0; k < span->words; ++k) {
      dvr2_config_word(state, span, k, config->coef[span->index + k]);
    }
  }
}

enum {
  DVR2_PREDELAY_RAMP = 0x0d,
  DVR2_PREDELAY_A = 0xea,
  DVR2_PREDELAY_B = 0xec,
  DVR2_PREDELAY_A_GAIN = 0xed,
  DVR2_PREDELAY_B_GAIN = 0xef,
};

static void dvr2_predelay_update(r4k_dvr2_state *state, int32_t length, bool restart) {
  const bool active_a = dvr2_y_word(state, DVR2_PREDELAY_A_GAIN) != 0;
  const bool retime = length != dvr2_y_word(state, active_a ? DVR2_PREDELAY_A : DVR2_PREDELAY_B);
  if (retime) {
    dvr2_y_put(state, active_a ? DVR2_PREDELAY_B : DVR2_PREDELAY_A, length);
    dvr2_y_put(state, DVR2_PREDELAY_A_GAIN, active_a ? 0 : -0x800000);
    dvr2_y_put(state, DVR2_PREDELAY_B_GAIN, active_a ? -0x800000 : 0);
  }
  if (retime || restart) {
    dvr2_x_put(state, DVR2_PREDELAY_RAMP, 0x1a1000);
  }
}

static void dvr2_config_update(r4k_dvr2_state *state, const r4k_dvr2_config *config) {
  if (config == NULL || config->sample_rate != state->sample_rate) {
    return;
  }
  const bool mode_switch = config->legacy_mode != state->applied.legacy_mode;
  if (!mode_switch && memcmp(config->coef, state->applied.coef, sizeof config->coef) == 0) {
    return;
  }
  enum { MOD_LEVEL = R4K_DVR2_COEF_Y_OUTPUT + 0x14f - 0x0f1 };
  const bool mod_change = config->coef[MOD_LEVEL] != state->applied.coef[MOD_LEVEL];
  if (mode_switch) {
    dvr2_x_put(state, 0x08, 0);
  }
  if (mode_switch || mod_change) {
    memset(state->x_accumulators, 0, sizeof state->x_accumulators);
  }
  dvr2_predelay_update(state, config->coef[R4K_DVR2_COEF_Y_PREDELAY_B], mode_switch);
  for (unsigned i = 0; i < R4K_DVR2_COEF_SPANS; ++i) {
    const r4k_dvr2_coef_span *span = &r4k_dvr2_coef_spans[i];
    for (unsigned k = 0; k < span->words; ++k) {
      const unsigned index = (unsigned)span->index + k;
      const unsigned address = span->address + k;
      /* The first tank filter loads on recall, not on live edits. */
      if (span->y ? (address >= 0x69 && address <= 0x6d) ||
                        (index >= R4K_DVR2_COEF_Y_PREDELAY_A && index < R4K_DVR2_COEF_Y_OUTPUT)
                  : address == DVR2_PREDELAY_RAMP) {
        continue;
      }
      /* A depth edit restarts the modulator, not the delay tank. */
      const bool mod_seed = span->y ? address >= 0xc5 && address <= 0xca : address == 0xd7;
      const bool mod_init = span->y ? address >= 0x149 && address <= 0x14c : address == 0xd9;
      const bool reset = ((mode_switch || mod_change) && mod_seed) || (mod_change && mod_init);
      if (reset || config->coef[index] != state->applied.coef[index]) {
        dvr2_config_word(state, span, k, config->coef[index]);
      }
    }
  }
  state->applied = *config;
}

static void dvr2_settle(r4k_dvr2_state *state, unsigned blocks) {
  const int32_t silence[2 * R4K_CHUNK_FRAMES] = {0};
  int32_t output[4 * R4K_CHUNK_FRAMES];
  for (unsigned block = 0; block < blocks; ++block) {
    r4k_dvr2_audio_block(state, silence, output);
  }
}

static void dvr2_render(r4k_dvr2_state *state, const r4k_dvr2_config *config,
                        const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS],
                        int32_t output[R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  dvr2_config_update(state, config);
  int32_t status[4 * R4K_CHUNK_FRAMES];
  r4k_dvr2_audio_block(state, input, status);
  int32_t aperture[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  r4k_dvr2_output_read(state, aperture);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      output[R4K_CHANNELS * frame + channel] = aperture[R4K_CHUNK_FRAMES * channel + frame];
    }
  }
}

static void dvr2_frame(r4k_dvr2_state *state, const r4k_dvr2_config *config,
                       const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (r4k_chunk_frame(&state->chunk, in, out)) {
    dvr2_render(state, config, state->chunk.in, state->chunk.out);
  }
}

R4K_PROCESS_DEFINE(dvr2, dvr2_frame)

void r4k_dvr2_state_init(r4k_dvr2_state *state, const r4k_dvr2_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  r4k_dvr2_reset(state);
  state->sample_rate = config->sample_rate;
  state->x_control[0x10] = r4k_rate_is_double(config->sample_rate) ? 1 : 0;
  switch (config->sample_rate) {
  case 44100:
  case 88200:
    state->impulse_words = R4K_DVR2_IMPULSE_44K_WORDS;
    for (unsigned i = 0; i < state->impulse_words; ++i) {
      state->impulse[i] = r4k_s24(r4k_tables_dvr2_impulse_44k_table[i]);
    }
    break;
  case 48000:
  case 96000:
    state->impulse_words = R4K_DVR2_IMPULSE_48K_WORDS;
    for (unsigned i = 0; i < state->impulse_words; ++i) {
      state->impulse[i] = r4k_s24(r4k_tables_dvr2_impulse_48k_table[i]);
    }
    break;
  default:
    break;
  }
  dvr2_config_apply(state, config);
  state->applied = *config;
  for (unsigned i = 0; i < 5; ++i) {
    state->y_mixer[DVR2_ROTATION_TARGET - 0x420 + i] = k_rotation_trim[i];
  }
  dvr2_settle(state, R4K_DVR2_STARTUP_BLOCKS);
  state->chunk = (r4k_chunk){0};
  int32_t aperture[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  r4k_dvr2_output_read(state, aperture);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      state->chunk.out[R4K_CHANNELS * frame + channel] =
          aperture[R4K_CHUNK_FRAMES * channel + frame];
    }
  }
}

# pjpg against the other lossless JPEG recompressors

Measured by a separate session on pjpg's archive version 52 (December 2026), on a machine of
4 cores (AVX2) and 15 GB. Files: the photograph sets pjpg was tuned and checked on (train 27,
val 19, kjt 36, qset 31; not in the tree). "pjpg" is the tree as it was then, built with
`clang++ -O2 -march=x86-64-v3 ...` as README.md gives it. The section "pjpg version 130" gives
pjpg's sizes and times at version 130 against the other tools' sizes measured then (not run
again), and the per-file table has a column for it. Of the
hypotheses at the end, the session tested the fourth (worse); its test of the first was not
retrieved.

## Tools and versions

| Tool | Source | Version | Build | Options used |
|---|---|---|---|---|
| pjpg | the given tree | archive version 52 | clang 18.1.3, the given command line | `c` / `d` |
| paq8px | github.com/hxim/paq8px, HEAD = tag v218 (a6e1bf1, 2026-12-10, the newest release) | v218 | `build/build-linux-with-gcc.sh` (g++ 13.3, -O3, static) | `-9` (4.2 GB level; -12 needs 24 GB, more than the machine has; the JPEG model is the same at every level, only hash-table sizes differ) |
| Lepton | github.com/dropbox/lepton, HEAD f34c7f4 (2023-02-13) | v1.0-f34c7f4 | autogen/configure/make | `-singlethread -allowprogressive` (one thread: the smallest output) |
| packJPG | github.com/packjpg/packJPG, HEAD 584297f | v2.5n | `make` in source/ | `-np -o` |
| JPEG XL | github.com/libjxl/libjxl, HEAD 00f73b0 (2026-12-08) | cjxl/djxl v0.14.0 | cmake Release, ninja cjxl djxl | `cjxl -e 9 --num_threads=1 in.jpg out.jxl` (lossless JPEG transcoding is cjxl's default for a JPEG input), `djxl --num_threads=1 out.jxl back.jpg` |

## Round trips

Every file of train, val, kjt and qset (113) was compressed and decompressed by each of the five tools
and compared with `cmp`: **all 565 round trips exact** (djxl reconstructs the identical JPEG for all 113).
The same for the 28 single images split out of qset's multi-image files (below): 140 more, all exact.

## Sizes per set (bytes; in brackets: against pjpg)

| set | files | original | pjpg | paq8px -9 | lepton | packJPG | cjxl -e 9 |
|---|---|---|---|---|---|---|---|
| train | 27 | 3,045,133 | 2,158,398 | 2,240,095 (+3.79%) | 2,430,013 (+12.58%) | 2,402,079 (+11.29%) | 2,487,156 (+15.23%) |
| val | 19 | 940,741 | 624,457 | 674,632 (+8.03%) | 709,685 (+13.65%) | 701,457 (+12.33%) | 740,775 (+18.63%) |
| kjt | 36 | 2,981,832 | 2,183,910 | 2,347,426 (+7.49%) | 2,424,757 (+11.03%) | 2,394,144 (+9.63%) | 2,540,645 (+16.33%) |
| qset | 31 | 8,890,012 | 5,409,781 | 6,479,595 (+19.78%) | 7,726,714 (+42.83%) | 7,809,258 (+44.35%) | 7,982,796 (+47.56%) |


Over the held-out sets (val+kjt+qset, 86 files) pjpg is 8,218,148 bytes; paq8px 9,501,653 (+15.6 %),
packJPG 10,904,859, Lepton 10,861,156, cjxl 11,264,216.

**qset is not what its description says**: all 31 files are baseline (none progressive), and 10 of them hold
more than one image: PM50..PM95 and PS50..PS95 are A0.jpg followed by one other image (M* or S*), UPAN
holds U0..U5 and VPAN V0..V5 (six 1280x720 frames of a pan). pjpg codes a later image with the one before
as context (archive versions 8/9/49/50), the other tools code only the first image well: Lepton, packJPG and cjxl
treat the rest as trailing bytes, paq8px codes each image alone. Split into their 28 images and each compressed
alone: pjpg 3,721,718, paq8px 3,756,735, packJPG 4,067,335, Lepton 4,082,770, cjxl 4,312,512 bytes.
The pjpg file sizes against the same images each alone: PS50/75/85/95 146,970 / 154,320 / 164,763 / 230,100
against 179,824 / 203,047 / 226,802 / 334,260; UPAN 540,046 against 916,692, VPAN 573,428 against 925,323;
PM* are within 10 bytes of their images alone (M* is not taken as context of A0's content). So most of pjpg's
lead on qset (+19.8 % for paq8px) is the inter-image context; on its 21 single-image files paq8px is only
0.6 % to 1.2 % larger than pjpg (V2 and V5 0.8 % smaller).

Progressive files (21: train/val ihc_m3, camera_m3, ..., kjt's twelve *_q50_420p): paq8px does not model
progressive scans (its JPEG model is baseline-only), so it is 20-70 % larger there; Lepton, packJPG and
cjxl handle them; pjpg leads all of them by 7-28 %.

## Time and memory

One core, files one after another, the least loaded machine (Lepton, packJPG, cjxl, pjpg). paq8px ran three
files at a time on the four cores (its times are each file's own wall time, from its own report).
Sums over the sets (ms):

| Tool | train comp / decomp | val | kjt | qset | peak RSS |
|---|---|---|---|---|---|
| pjpg | 6,673 / 6,886 | 1,975 / 1,999 | 6,859 / 7,095 | 20,714 / 19,305 | 20-110 MB |
| paq8px -9 | 278,400 / 283,060 | 113,080 / 111,340 | 328,540 / 327,940 | 529,350 / 547,170 | 2.2-3.6 GB |
| Lepton | 1,275 / 590 | 481 / 226 | 1,381 / 638 | 2,178 / 956 | 17 MB |
| packJPG | 1,066 / 1,060 | 361 / 351 | 1,164 / 1,166 | 3,883 / 3,845 | 17 MB |
| cjxl -e 9 / djxl | 5,230 / 395 | 1,805 / 182 | 5,343 / 502 | 10,858 / 623 | 63 MB |

pjpg is about 40x faster than paq8px -9 and 5-10x slower than Lepton and packJPG.

## pjpg version 130

pjpg at archive version 130 (built as README.md gives it) against the other tools' sizes above,
which were not measured again. All 113 files round-trip exactly.

| set | files | original | pjpg 52 | pjpg 130 | paq8px -9 | lepton | packJPG | cjxl -e 9 |
|---|---|---|---|---|---|---|---|---|
| train | 27 | 3,045,133 | 2,158,398 | 2,102,355 (-2.60%) | 2,240,095 (+6.55%) | 2,430,013 (+15.59%) | 2,402,079 (+14.26%) | 2,487,156 (+18.30%) |
| val | 19 | 940,741 | 624,457 | 605,147 (-3.09%) | 674,632 (+11.48%) | 709,685 (+17.27%) | 701,457 (+15.92%) | 740,775 (+22.41%) |
| kjt | 36 | 2,981,832 | 2,183,910 | 2,136,554 (-2.17%) | 2,347,426 (+9.87%) | 2,424,757 (+13.49%) | 2,394,144 (+12.06%) | 2,540,645 (+18.91%) |
| qset | 31 | 8,890,012 | 5,409,781 | 5,291,047 (-2.19%) | 6,479,595 (+22.46%) | 7,726,714 (+46.03%) | 7,809,258 (+47.59%) | 7,982,796 (+50.87%) |
| held out | 86 | 12,812,585 | 8,218,148 | 8,032,748 (-2.26%) | 9,501,653 (+18.29%) | 10,861,156 (+35.21%) | 10,904,859 (+35.76%) | 11,264,216 (+40.23%) |

(In brackets: pjpg 130 against pjpg 52, the others against pjpg 130.) pjpg's archive is now the
smallest of every file: paq8px -9, smaller than version 52 on 11 files and version 87 on 4,
is smaller than version 130 on none. The closest are the deep-sky photographs
hubble_deep_field_m1 (94,994 against 95,067 bytes) and _m4 (113,417 against 113,601), then
gravel_m2 (114,211 against 114,890) and hubble_deep_field_orig (393,775 against 398,412);
retina_m2, version 52's largest loss (0.979), is now 229,200 against 232,963.

Times on one core (`taskset -c 1`, the default threads), the least of three runs a file, summed
(ms; version 52's in brackets): train 8,430 / 7,951 (6,673 / 6,886), val 2,425 / 2,285
(1,975 / 1,999), kjt 8,584 / 8,229 (6,859 / 7,095), qset 26,721 / 25,174 (20,714 / 19,305):
compressing 23 to 29 % slower than version 52, decompressing 14 to 30 %, for archives 2.2 to
3.1 % smaller; still about 30 times as fast as paq8px -9.

## Per-file sizes

(subs: chroma subsampling, mode: baseline or progressive, Q: the IJG quality the luma table matches)

| set | file | orig | pjpg | pjpg 130 | paq8px | lepton | packJPG | jxl | paq8px/pjpg | subs | mode | Q |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| kjt | kodim02_q50_420p.jpg | 31709 | 22082 | 21375 | 30451 | 25671 | 25333 | 27518 | 1.3790 | 420 | prog | 50 |
| kjt | kodim02_q75_420.jpg | 54646 | 38768 | 37822 | 40388 | 43864 | 43141 | 46511 | 1.0418 | 420 | base | 75 |
| kjt | kodim02_q90_444.jpg | 125939 | 89441 | 87701 | 91400 | 102187 | 100060 | 107585 | 1.0219 | 444 | base | 90 |
| kjt | kodim04_q50_420p.jpg | 35326 | 24678 | 23641 | 34647 | 28194 | 27932 | 30486 | 1.4040 | 420 | prog | 50 |
| kjt | kodim04_q75_420.jpg | 57276 | 40928 | 39550 | 42254 | 45731 | 45125 | 48990 | 1.0324 | 420 | base | 75 |
| kjt | kodim04_q90_444.jpg | 124115 | 89526 | 86700 | 90831 | 99480 | 98618 | 104406 | 1.0146 | 444 | base | 90 |
| kjt | kodim06_q50_420p.jpg | 47415 | 34544 | 34082 | 45889 | 38725 | 38464 | 40423 | 1.3284 | 420 | prog | 50 |
| kjt | kodim06_q75_420.jpg | 74325 | 54132 | 53500 | 55955 | 59899 | 59191 | 62169 | 1.0337 | 420 | base | 75 |
| kjt | kodim06_q90_444.jpg | 144229 | 105585 | 104170 | 107789 | 118224 | 116314 | 120069 | 1.0209 | 444 | base | 90 |
| kjt | kodim08_q50_420p.jpg | 66623 | 49620 | 48519 | 65710 | 54920 | 54558 | 60053 | 1.3243 | 420 | prog | 50 |
| kjt | kodim08_q75_420.jpg | 101739 | 75356 | 73957 | 77785 | 82493 | 81806 | 88842 | 1.0322 | 420 | base | 75 |
| kjt | kodim08_q90_444.jpg | 193411 | 142324 | 139955 | 145012 | 157193 | 154670 | 165203 | 1.0189 | 444 | base | 90 |
| kjt | kodim10_q50_420p.jpg | 33077 | 22002 | 20953 | 32445 | 25624 | 25487 | 28552 | 1.4746 | 420 | prog | 50 |
| kjt | kodim10_q75_420.jpg | 52304 | 36205 | 34718 | 37712 | 41391 | 40864 | 45363 | 1.0416 | 420 | base | 75 |
| kjt | kodim10_q90_444.jpg | 111477 | 79476 | 76945 | 81295 | 89313 | 88769 | 95407 | 1.0229 | 444 | base | 90 |
| kjt | kodim12_q50_420p.jpg | 29963 | 20196 | 19710 | 28681 | 23243 | 23156 | 25437 | 1.4201 | 420 | prog | 50 |
| kjt | kodim12_q75_420.jpg | 49675 | 34034 | 33354 | 35267 | 38256 | 37823 | 41438 | 1.0362 | 420 | base | 75 |
| kjt | kodim12_q90_444.jpg | 102324 | 74586 | 73105 | 75823 | 82242 | 81651 | 87079 | 1.0166 | 444 | base | 90 |
| kjt | kodim14_q50_420p.jpg | 54020 | 41140 | 40242 | 53080 | 44942 | 44611 | 47550 | 1.2902 | 420 | prog | 50 |
| kjt | kodim14_q75_420.jpg | 84678 | 63900 | 62684 | 65197 | 69314 | 68598 | 72463 | 1.0203 | 420 | base | 75 |
| kjt | kodim14_q90_444.jpg | 168916 | 124886 | 122118 | 126249 | 138079 | 135885 | 142157 | 1.0109 | 444 | base | 90 |
| kjt | kodim16_q50_420p.jpg | 35797 | 24980 | 24547 | 34775 | 28442 | 28365 | 30056 | 1.3921 | 420 | prog | 50 |
| kjt | kodim16_q75_420.jpg | 57203 | 40386 | 39841 | 42011 | 45247 | 44765 | 47485 | 1.0402 | 420 | base | 75 |
| kjt | kodim16_q90_444.jpg | 114128 | 82956 | 81753 | 84919 | 92331 | 91750 | 95728 | 1.0237 | 444 | base | 90 |
| kjt | kodim18_q50_420p.jpg | 52391 | 40776 | 39919 | 51709 | 44383 | 43881 | 45941 | 1.2681 | 420 | prog | 50 |
| kjt | kodim18_q75_420.jpg | 82993 | 63821 | 62707 | 65216 | 69110 | 68206 | 70927 | 1.0219 | 420 | base | 75 |
| kjt | kodim18_q90_444.jpg | 172830 | 129810 | 127435 | 130974 | 142258 | 139705 | 144097 | 1.0090 | 444 | base | 90 |
| kjt | kodim20_q50_420p.jpg | 28015 | 19390 | 18604 | 26641 | 22466 | 22264 | 24169 | 1.3740 | 420 | prog | 50 |
| kjt | kodim20_q75_420.jpg | 45346 | 31245 | 30266 | 32169 | 35614 | 34970 | 37502 | 1.0296 | 420 | base | 75 |
| kjt | kodim20_q90_444.jpg | 96769 | 69039 | 67203 | 69852 | 78098 | 77102 | 80596 | 1.0118 | 444 | base | 90 |
| kjt | kodim22_q50_420p.jpg | 41850 | 31507 | 30861 | 41044 | 34782 | 34470 | 37140 | 1.3027 | 420 | prog | 50 |
| kjt | kodim22_q75_420.jpg | 67815 | 51230 | 50324 | 52699 | 55741 | 55107 | 58822 | 1.0287 | 420 | base | 75 |
| kjt | kodim22_q90_444.jpg | 148092 | 111067 | 108846 | 112664 | 121543 | 119599 | 126013 | 1.0144 | 444 | base | 90 |
| kjt | kodim24_q50_420p.jpg | 51629 | 39994 | 39024 | 51044 | 43632 | 43130 | 45878 | 1.2763 | 420 | prog | 50 |
| kjt | kodim24_q75_420.jpg | 80551 | 61736 | 60413 | 63219 | 66889 | 66004 | 69989 | 1.0240 | 420 | base | 75 |
| kjt | kodim24_q90_444.jpg | 163236 | 122564 | 120010 | 124630 | 135236 | 132770 | 138601 | 1.0169 | 444 | base | 90 |
| qset | A0.jpg | 193880 | 139408 | 136488 | 140713 | 154919 | 153474 | 165613 | 1.0094 | 444 | base | 90 |
| qset | M50.jpg | 56977 | 39330 | 38149 | 40360 | 44025 | 44127 | 48762 | 1.0262 | 420 | base | 50 |
| qset | M75.jpg | 86911 | 62078 | 60482 | 63378 | 68700 | 68753 | 74651 | 1.0209 | 420 | base | 75 |
| qset | M85.jpg | 117272 | 85419 | 83529 | 87056 | 94041 | 93933 | 100941 | 1.0192 | 420 | base | 85 |
| qset | M95.jpg | 265237 | 191311 | 187749 | 192475 | 213977 | 210471 | 225852 | 1.0061 | 444 | base | 95 |
| qset | PM50.jpg | 250857 | 178729 | 174577 | 180804 | 211726 | 217028 | 222592 | 1.0116 | 444 | base | 90 |
| qset | PM75.jpg | 280791 | 201366 | 196811 | 203644 | 241713 | 249240 | 252528 | 1.0113 | 444 | base | 90 |
| qset | PM85.jpg | 311152 | 224497 | 219706 | 227192 | 272120 | 281287 | 282889 | 1.0120 | 444 | base | 90 |
| qset | PM95.jpg | 459117 | 249700 | 244721 | 332562 | 420101 | 434418 | 430854 | 1.3318 | 444 | base | 90 |
| qset | PS50.jpg | 252422 | 146970 | 143491 | 181921 | 213306 | 218577 | 224157 | 1.2378 | 444 | base | 90 |
| qset | PS75.jpg | 282963 | 154320 | 150704 | 205221 | 243894 | 251541 | 254700 | 1.3298 | 444 | base | 90 |
| qset | PS85.jpg | 313891 | 164763 | 160680 | 229175 | 274874 | 284240 | 285628 | 1.3909 | 444 | base | 90 |
| qset | PS95.jpg | 463772 | 230100 | 225104 | 310120 | 424776 | 439344 | 435509 | 1.3478 | 444 | base | 90 |
| qset | S50.jpg | 58542 | 40416 | 39188 | 41481 | 45231 | 45341 | 50136 | 1.0264 | 420 | base | 50 |
| qset | S75.jpg | 89083 | 63639 | 61987 | 64952 | 70433 | 70509 | 76553 | 1.0206 | 420 | base | 75 |
| qset | S85.jpg | 120011 | 87394 | 85437 | 89050 | 96225 | 96137 | 103312 | 1.0189 | 420 | base | 85 |
| qset | S95.jpg | 269892 | 194852 | 191156 | 195957 | 217930 | 214472 | 230164 | 1.0057 | 444 | base | 95 |
| qset | U0.jpg | 206771 | 152913 | 149950 | 154750 | 165341 | 165388 | 172667 | 1.0120 | 420 | base | 85 |
| qset | U1.jpg | 206499 | 152839 | 149819 | 154596 | 165162 | 165195 | 172381 | 1.0115 | 420 | base | 85 |
| qset | U2.jpg | 207111 | 153346 | 150339 | 155051 | 165700 | 165746 | 172933 | 1.0111 | 420 | base | 85 |
| qset | U3.jpg | 207233 | 153392 | 150320 | 155095 | 165646 | 165622 | 172951 | 1.0111 | 420 | base | 85 |
| qset | U4.jpg | 206100 | 152434 | 149432 | 154087 | 164653 | 164598 | 171933 | 1.0108 | 420 | base | 85 |
| qset | U5.jpg | 205137 | 151768 | 148696 | 153335 | 164003 | 163906 | 171373 | 1.0103 | 420 | base | 85 |
| qset | UPAN.jpg | 1238851 | 540046 | 529733 | 911707 | 1197321 | 1198057 | 1204751 | 1.6882 | 420 | base | 85 |
| qset | V0.jpg | 191889 | 139415 | 136682 | 141142 | 151144 | 151001 | 158083 | 1.0124 | 420 | base | 80 |
| qset | V1.jpg | 206499 | 152839 | 149819 | 154596 | 165162 | 165195 | 172381 | 1.0115 | 420 | base | 85 |
| qset | V2.jpg | 237656 | 171275 | 166049 | 169946 | 185902 | 187585 | 191705 | 0.9922 | 420 | base | 90 |
| qset | V3.jpg | 192463 | 139830 | 137012 | 141483 | 151414 | 151238 | 158352 | 1.0118 | 420 | base | 80 |
| qset | V4.jpg | 206100 | 152434 | 149432 | 154087 | 164653 | 164598 | 171933 | 1.0108 | 420 | base | 85 |
| qset | V5.jpg | 235163 | 169530 | 164277 | 168154 | 184076 | 185728 | 190545 | 0.9919 | 420 | base | 90 |
| qset | VPAN.jpg | 1269770 | 573428 | 559528 | 925505 | 1228546 | 1242509 | 1235967 | 1.6140 | 420 | base | 80 |
| train | astronaut_m0.jpg | 68052 | 48883 | 47163 | 49976 | 54591 | 53956 | 58081 | 1.0224 | 420 | base | 90 |
| train | astronaut_m2.jpg | 128066 | 91204 | 88220 | 92508 | 102749 | 100673 | 105910 | 1.0143 | 444 | base | 95 |
| train | brick_m1.jpg | 24754 | 14395 | 13779 | 14966 | 16757 | 16889 | 19734 | 1.0397 | gray | base | 75 |
| train | brick_m4.jpg | 27489 | 17081 | 16382 | 17699 | 19572 | 19843 | 22774 | 1.0362 | gray | base | 80 |
| train | camera_m1.jpg | 34472 | 25906 | 25261 | 26541 | 28560 | 27938 | 29668 | 1.0245 | gray | base | 75 |
| train | camera_m3.jpg | 44468 | 36130 | 35389 | 43730 | 39379 | 38836 | 40343 | 1.2104 | gray | prog | 85 |
| train | chelsea_m2.jpg | 63306 | 45550 | 44430 | 47020 | 51073 | 50223 | 53059 | 1.0323 | 444 | base | 95 |
| train | chelsea_m4.jpg | 23151 | 16899 | 16344 | 17665 | 19087 | 18840 | 20406 | 1.0453 | 420 | base | 80 |
| train | coffee_m1.jpg | 41606 | 29936 | 28582 | 31203 | 34144 | 33467 | 35881 | 1.0423 | 420 | base | 75 |
| train | coffee_m3.jpg | 60433 | 45339 | 43311 | 59805 | 51667 | 51209 | 53864 | 1.3191 | 422 | prog | 85 |
| train | coins_m0.jpg | 35155 | 25502 | 24865 | 25956 | 28300 | 28111 | 28927 | 1.0178 | gray | base | 90 |
| train | coins_m2.jpg | 46012 | 27544 | 26022 | 27149 | 32388 | 31373 | 29995 | 0.9857 | gray | base | 95 |
| train | grass_m0.jpg | 133935 | 104642 | 103791 | 105198 | 110847 | 108454 | 109863 | 1.0053 | gray | base | 90 |
| train | grass_m2.jpg | 180381 | 116367 | 114809 | 116372 | 125052 | 120934 | 122109 | 1.0000 | gray | base | 95 |
| train | hubble_deep_field_m1.jpg | 132478 | 96800 | 94994 | 95067 | 108426 | 107119 | 106969 | 0.9821 | 420 | base | 75 |
| train | hubble_deep_field_m4.jpg | 152817 | 115385 | 113417 | 113601 | 128173 | 126799 | 126098 | 0.9845 | 420 | base | 80 |
| train | hubble_deep_field_orig.jpg | 527940 | 399438 | 393775 | 398412 | 456148 | 445886 | 433515 | 0.9974 | 444 | base | 95 |
| train | ihc_m1.jpg | 53980 | 39785 | 38754 | 40501 | 43583 | 43229 | 45961 | 1.0180 | 420 | base | 75 |
| train | ihc_m3.jpg | 73093 | 55622 | 54304 | 72269 | 61349 | 61577 | 65063 | 1.2993 | 422 | prog | 85 |
| train | motorcycle_left_m0.jpg | 118818 | 86938 | 84903 | 88777 | 95790 | 95037 | 102345 | 1.0212 | 420 | base | 90 |
| train | motorcycle_left_m3.jpg | 99018 | 74296 | 72166 | 98067 | 83054 | 82898 | 89959 | 1.3199 | 422 | prog | 85 |
| train | retina_m2.jpg | 371183 | 237886 | 229200 | 232963 | 269115 | 269712 | 289322 | 0.9793 | 444 | base | 95 |
| train | retina_m4.jpg | 124899 | 81571 | 77180 | 80771 | 92909 | 93943 | 101989 | 0.9902 | 420 | base | 80 |
| train | retina_orig.jpg | 269564 | 180636 | 174353 | 179658 | 203471 | 202328 | 219753 | 0.9946 | 420 | base | 94 |
| train | rocket_m0.jpg | 51959 | 36523 | 35714 | 38544 | 42233 | 41447 | 43598 | 1.0553 | 420 | base | 90 |
| train | rocket_m3.jpg | 45579 | 32203 | 31277 | 44658 | 38138 | 37838 | 39492 | 1.3868 | 422 | prog | 85 |
| train | rocket_orig.jpg | 112525 | 75937 | 73970 | 81019 | 93458 | 93520 | 92478 | 1.0669 | 444 | base | 95 |
| val | cell_m2.jpg | 36391 | 18675 | 17934 | 20340 | 23099 | 23551 | 29609 | 1.0892 | gray | base | 95 |
| val | cell_m4.jpg | 15511 | 8328 | 7599 | 8673 | 10004 | 10094 | 12969 | 1.0414 | gray | base | 80 |
| val | clock_motion_m1.jpg | 3604 | 1385 | 1301 | 1655 | 2119 | 1850 | 2437 | 1.1949 | gray | base | 75 |
| val | clock_motion_m3.jpg | 4336 | 2366 | 2267 | 4081 | 3136 | 3040 | 3563 | 1.7249 | gray | prog | 85 |
| val | color_m0.jpg | 13175 | 4206 | 3821 | 5031 | 6667 | 6625 | 8668 | 1.1961 | 420 | base | 90 |
| val | color_m2.jpg | 26977 | 9785 | 9065 | 10496 | 14367 | 14454 | 16325 | 1.0727 | 444 | base | 95 |
| val | grace_hopper_m0.jpg | 86089 | 50871 | 49274 | 51221 | 57598 | 56089 | 57449 | 1.0069 | 420 | base | 90 |
| val | grace_hopper_m2.jpg | 130946 | 72080 | 68154 | 70560 | 86530 | 85261 | 82024 | 0.9789 | 444 | base | 95 |
| val | grace_hopper_orig.jpg | 61306 | 46549 | 45571 | 47443 | 51550 | 51064 | 52873 | 1.0192 | 420 | base | 80 |
| val | gravel_m2.jpg | 154911 | 115195 | 114211 | 114890 | 122221 | 119947 | 122341 | 0.9974 | gray | base | 95 |
| val | gravel_m4.jpg | 77107 | 59414 | 58619 | 59439 | 62926 | 62592 | 64666 | 1.0004 | gray | base | 80 |
| val | logo_m0.jpg | 40155 | 25702 | 23874 | 27135 | 31657 | 31159 | 33899 | 1.0558 | 420 | base | 90 |
| val | logo_m3.jpg | 34954 | 21880 | 19821 | 34023 | 27952 | 27953 | 30443 | 1.5550 | 422 | prog | 85 |
| val | moon_m0.jpg | 31989 | 22942 | 22813 | 23740 | 25025 | 24707 | 25494 | 1.0348 | gray | base | 90 |
| val | moon_m3.jpg | 22623 | 17394 | 17220 | 22346 | 18922 | 18770 | 19318 | 1.2847 | gray | prog | 85 |
| val | motorcycle_right_m1.jpg | 70571 | 50616 | 49133 | 52185 | 56315 | 55852 | 61778 | 1.0310 | 420 | base | 75 |
| val | motorcycle_right_m3.jpg | 97796 | 73299 | 71171 | 96927 | 81942 | 81760 | 88991 | 1.3224 | 422 | prog | 85 |
| val | page_m1.jpg | 15598 | 11557 | 11369 | 12016 | 13480 | 12861 | 13696 | 1.0397 | gray | base | 75 |
| val | page_m4.jpg | 16702 | 12213 | 11930 | 12431 | 14175 | 13828 | 14232 | 1.0178 | gray | base | 80 |


## Where pjpg loses

(Version 52's losses, as measured then; at version 130 there are none, section "pjpg version 130".)

paq8px is the only tool that is ever smaller than pjpg. It is smaller on 11 of the 113 files, all baseline, all
single images:

| file | set | kind | pjpg | paq8px | paq8px/pjpg |
|---|---|---|---|---|---|
| grace_hopper_m2 | val | 4:4:4 q95, portrait | 72,080 | 70,560 | 0.979 |
| retina_m2 | train | 4:4:4 q95, fundus photo (smooth, fine noise, black corners) | 237,886 | 232,963 | 0.979 |
| hubble_deep_field_m1 | train | 4:2:0 q75, black sky with noise and stars | 96,800 | 95,067 | 0.982 |
| hubble_deep_field_m4 | train | 4:2:0 q80 | 115,385 | 113,601 | 0.985 |
| coins_m2 | train | gray q95, texture | 27,544 | 27,149 | 0.986 |
| retina_m4 | train | 4:2:0 q80 | 81,571 | 80,771 | 0.990 |
| V5 | qset | 4:2:0 q90, 1280x720 | 169,530 | 168,154 | 0.992 |
| V2 | qset | 4:2:0 q90 | 171,275 | 169,946 | 0.992 |
| retina_orig | train | 4:2:0 q94 | 180,636 | 179,658 | 0.995 |
| gravel_m2 | val | gray q95, texture | 115,195 | 114,890 | 0.997 |
| hubble_deep_field_orig | train | 4:4:4 q95 | 399,438 | 398,412 | 0.997 |

and within 1 % of pjpg on 15 more (grass_m0/m2, gravel_m4, S95, M95, A0, grace_hopper_m0, the U* frames,
kodim14/18 at q90 4:4:4). The pattern: **baseline images at high quality (q90-95), 4:4:4 or gray, and
images of smooth content under fine noise or sparse detail** (fundus, deep sky, microscopy, textures).
pjpg's lead is largest on progressive files (paq8px has no progressive model), on multi-image files, on small
and low-quality images (kodim*_q50 progressive: +8 to +47 %; clock_motion, color_m0 +19 %).

Against the same paq8px sizes (paq8px not run again), version 87 (whose archives of these 11 are version 86's)
leaves paq8px smaller on four of them: retina_m2 235,870 bytes against 232,963 (0.988), hubble_deep_field_m1
95,659 against 95,067 (0.994), hubble_deep_field_m4 114,158 against 113,601 (0.995) and retina_m4 80,842 against
80,771 (0.999). pjpg is now the smaller on the other seven: grace_hopper_m2 68,793, coins_m2 26,265, V5 166,580,
V2 168,279, retina_orig 179,573, gravel_m2 114,693 and hubble_deep_field_orig 395,666.

### Why: the costs split by component and kind

paq8px was instrumented (a copy, for measurement only: each coded bit's cost -log2 p added to the
component of its block and to the kind of the symbol it belongs to: DC; an AC symbol -- its Huffman code bits and
its extra bits -- that ends on an edge coefficient (first row or column), on an interior one, an EOB, or a ZRL).
pjpg was instrumented the same way (its -v costs per plane; a copy of the tree, not kept). Over the 82
baseline single-image files (bytes):

| group | comp | pjpg DC | paq DC | pjpg edges (cnt+val) | paq edge syms | pjpg 7x7 (cnt+val) | paq interior syms | paq EOB | pjpg AC | paq AC | paq AC/pjpg AC |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Q50 | C | 2375 | 2605 | 4223 | 3866 | 1502 | 1389 | 883 | 5726 | 6138 | 1.0720 |
| Q50 | Y | 6057 | 8627 | 35836 | 34126 | 29623 | 26877 | 2986 | 65460 | 63991 | 0.9776 |
| Q75 | C | 16307 | 18955 | 38904 | 36339 | 16780 | 16183 | 6334 | 55684 | 58857 | 1.0570 |
| Q75 | Y | 54842 | 72283 | 401302 | 392768 | 458749 | 437757 | 25872 | 860052 | 856399 | 0.9958 |
| Q80 | C | 9290 | 10810 | 18910 | 16882 | 8135 | 8063 | 3932 | 27045 | 28878 | 1.0678 |
| Q80 | Y | 37711 | 51187 | 259631 | 244301 | 302389 | 287281 | 15818 | 562021 | 547401 | 0.9740 |
| Q85 | C | 19325 | 21943 | 39800 | 38934 | 15735 | 17242 | 7745 | 55536 | 63922 | 1.1510 |
| Q85 | Y | 68531 | 94288 | 559038 | 536910 | 691723 | 666678 | 25716 | 1250762 | 1229305 | 0.9828 |
| Q90 | C | 71062 | 82163 | 179231 | 162118 | 95293 | 90497 | 24049 | 274525 | 276665 | 1.0078 |
| Q90 | Y | 83726 | 106075 | 689801 | 673834 | 987249 | 959762 | 31078 | 1677050 | 1664675 | 0.9926 |
| Q94 | C | 5033 | 6444 | 15339 | 13753 | 7941 | 7268 | 1833 | 23280 | 22855 | 0.9817 |
| Q94 | Y | 9874 | 15745 | 75200 | 70596 | 67182 | 59141 | 4607 | 142382 | 134345 | 0.9436 |
| Q95 | C | 60326 | 72215 | 207944 | 189151 | 143556 | 137337 | 20371 | 351500 | 346860 | 0.9868 |
| Q95 | Y | 49820 | 66408 | 451552 | 440632 | 680257 | 651116 | 17485 | 1131809 | 1109234 | 0.9801 |
| all | C | 183720 | 215137 | 504353 | 461046 | 288944 | 277981 | 65150 | 793298 | 804177 | 1.0137 |
| all | Y | 310565 | 414616 | 2472364 | 2393171 | 3217175 | 3088616 | 123565 | 5689540 | 5605353 | 0.9852 |
| kjt | C | 61933 | 71152 | 154467 | 138447 | 77745 | 72829 | 22105 | 232213 | 233382 | 1.0050 |
| kjt | Y | 73964 | 92944 | 607553 | 601778 | 836225 | 813993 | 31430 | 1443779 | 1447202 | 1.0024 |
| qset | C | 59256 | 70640 | 160250 | 152272 | 76423 | 71798 | 20275 | 236673 | 244345 | 1.0324 |
| qset | Y | 130598 | 178401 | 1040221 | 1000576 | 1277792 | 1224109 | 48839 | 2318013 | 2273525 | 0.9808 |
| sub420 | C | 62428 | 72679 | 139819 | 131923 | 63294 | 64748 | 23849 | 203113 | 220521 | 1.0857 |
| sub420 | Y | 197113 | 267870 | 1492557 | 1430686 | 1765597 | 1686294 | 81603 | 3258155 | 3198584 | 0.9817 |
| sub444 | C | 121291 | 142457 | 364534 | 329122 | 225650 | 213232 | 41300 | 590184 | 583656 | 0.9889 |
| sub444 | Y | 87573 | 111936 | 762365 | 750405 | 1114422 | 1074022 | 32909 | 1876787 | 1857337 | 0.9896 |
| subgray | Y | 25877 | 34809 | 217440 | 212079 | 337155 | 328299 | 9052 | 554596 | 549431 | 0.9907 |
| train | C | 54368 | 62892 | 167477 | 149470 | 124498 | 123181 | 20590 | 291976 | 293241 | 1.0043 |
| train | Y | 80119 | 108674 | 632252 | 604536 | 853342 | 811190 | 33412 | 1485594 | 1449139 | 0.9755 |
| val | C | 8160 | 10452 | 22157 | 20856 | 10277 | 10171 | 2179 | 32434 | 33207 | 1.0238 |
| val | Y | 25882 | 34596 | 192336 | 186280 | 249815 | 239323 | 9882 | 442152 | 435485 | 0.9849 |


(C: the two chroma planes together; "pjpg edges" are its edge counts and edge values, "paq edge syms" the
symbols ending on an edge coefficient, zero runs before it included; EOBs cannot be split between the two.)

- **DC**: pjpg is 25 % smaller (310,565 against 414,616 for luma): its DC predictions (boundary continuity,
  medians, a fit) are far stronger than paq8px's.
- **Chroma AC**: pjpg 1.4 % smaller (chroma-from-luma predictions, version 51's contexts).
- **Luma AC: paq8px is 1.5 % smaller** (5,605,353 against 5,689,540), on 74 of the 82 files, by up to 13 %
  (cell_m4 0.875, retina_m4 0.920, retina_orig 0.944, grace_hopper_m2 0.960, hubble_m1 0.962), and
  only on kjt is pjpg's luma AC as small (1.0024). Luma AC is about 70 % of every archive. pjpg wins overall
  because its DC and chroma leads outweigh this.

Per coefficient (luma, by u+v; pjpg's value costs against paq8px's symbols ending there, which also carry the
zero runs before them) on four training images: at low frequencies pjpg's values are cheaper than paq8px's
symbols (retina_m4 u+v=1..2: about equal; coins_m2, astronaut_m0: pjpg 3-9 % smaller at u+v <= 3),
while at high frequencies paq8px's symbols cost 1.5-4 times pjpg's values, the zero runs included. pjpg's counts
(7x7 count and two edge counts) cost 18,217 bytes in retina_m4's luma against paq8px's 4,081 for its EOBs and
ZRLs: for retina_m4 pjpg spends 62,215 bytes on luma AC, paq8px 57,253; for coins_m2 26,175 against 25,320.
pjpg's per-slot costs (retina_m4, all planes, bytes): interior zero flags 7,648, signs 4,912, exponents 4,189,
mantissas 1,541; edges' zero flags 5,196, signs 8,447, exponents 10,620, mantissas 5,726; counts 7x7 8,060,
edges 14,334. So the gap is in the sparse, noisy part of the luma: where values are 0 or +-1 and their positions,
not their sizes, cost the bits.

### What paq8px's JpegModel has (read from src/model/JpegModel.cpp, v218)

- It decodes the Huffman stream and models each bit of each symbol (code bits, then sign, then magnitude bits),
  in zigzag order: an interior coefficient sees its block's first row and column already decoded (`lcp[5]`,
  `lcp[6]`), which pjpg (komla-jpeg's order: the 7x7 interior first, then the two edges from the
  interior and the neighbours) never has.
- 42 hashed contexts of bit histories (two inputs each, stretch(p) and the linear p; unseen ones add 0, a
  state seen once half), 86 stationary maps, a direct map of (symbol, coefficient), an IndirectMap by position
  for Motion JPEG; contexts are joint hashes of the coefficient index with: `advPred` (the neighbour
  blocks' boundary-projected predictions, from the west, north, both, and an extrapolation), `runPred`
  (how far ahead a larger coefficient is expected), `lcp` (the in-block neighbours (u-1,v), (u,v-1), (u-2,v),
  (u,v-2), (u-1,v-1), (0,v), (u,0), rescaled to this coefficient's step, as signed logs), the previous
  component's same coefficient, `sSum` (sum of size categories so far in the block) and the last luma block's,
  the last symbol, the column, pixel features of the partly decoded block.
- An inner mixer (7 weight sets) and an outer 3-layer mixer whose first layer has 13 weight sets selected by:
  (symbol, coefficient) hashed, (symbol, frequency band), (predicted size category, |advPred[0]|, code length),
  the in-block neighbours' magnitudes, the run predictions, the missing neighbours, the place in the symbol,
  whether the prediction reaches the decoded size category, the coefficient and phase, **how many contexts are
  unseen**, the aligned coefficient, ...
- 15 APMs in chains (by symbol with each prediction's bucket), whose outputs enter the outer mixer as their
  stretched change to their input ("refinements") rather than being averaged.

Ablations of the instrumented paq8px on six training images (luma AC bytes, 250,878 as built): the column
contexts off +0.02 %; the pixel features off +0.04 %; the linear inputs off +0.03 %; half the 42 contexts
zeroed +0.04 %; the stationary maps' inputs zeroed +0.24 %; the APM refinements zeroed +0.46 %; all 13 outer
mixer weight sets collapsed to one +0.94 %. No single context matters: the lead comes from the size of the
ensemble and from mixing weight sets selected by many contexts plus APM refinements as inputs.

## Hypotheses

1. **The counts.** pjpg codes each block's 7x7 count and edge counts with a stock count family (ten counters,
   binary tree, no parametric input), and these cost 12-13 % of every archive; in noisy luma they are a third of
   the AC bits. paq8px's EOBs cost a quarter of that (the rest of the position information is in its run lengths,
   which it predicts from `runPred`). A count's tree that knew the distribution the values' own predictions
   imply (each coefficient's P(nonzero)) should code it in fewer bits. *Tested by the session, its result not retrieved; tested again since (PLAN.md section 16): 0.013 % smaller, not taken.*
2. **Mixer weight sets selected by more contexts**, in particular by how much the counters have seen (paq8px's
   "cold count" set: +0.9 % for all its sets collapsed) and by the distance of the decision's threshold from the
   prediction (paq8px's "does the prediction reach the size category"). pjpg selects its four mixers' weights by
   class, position, (left, wavg) and the logistic input's bucket only. (PLAN.md records a novelty-selected mixer
   at +0.01 %: not repeated.)
3. **APM outputs as mixer inputs.** paq8px feeds its APMs' changes to the mixer (+0.46 %); pjpg averages
   three APMs with fixed weights after the final mixer (a learnt mixer of the four was measured worse in PLAN.md).
   *Tested since (PLAN.md section 16): two APMs on the first mixer's output as final-mixer inputs, 0.019 % larger.*
4. **Counter confidence.** paq8px gives an unseen context 0 and a once-seen one half weight; pjpg's counters
   give stretch(p) whatever their count. *Tested by the session (input scaled by the count): worse.*
5. **In-block edge coefficients for the interior** (paq8px's strong `lcp[5]`, `lcp[6]` context): pjpg's coding
   order cannot give them, and changing the order would cost its edge predictions (Lakhani continuity needs the
   interior). Not tested: too large a change.
6. **Position contexts** (paq8px's "strong" `column` contexts): its own ablation shows them worth 0.02 %; not
   worth trying.

# Virtual geometry GPU time, before and after (item 96)

Written by `VGPerfBenchmark` on AMD Radeon 8060S Graphics (RADV STRIX_HALO) (Vulkan), 1920x1080, editor batch mode, Vulkan timestamps averaged over 30 frames after 16 warm-up frames. Shadows as in the showcase: 200 m, 2 cascades, 2048 map, soft. "differ" = pixels with a channel more than 10/255 away from the baseline image.

## test scene rocks, wide

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks |
|---|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.017 | 0.022 | 0.037 | 0.017 | 0.016 | 0.022 |
| VG shadow cull | 0.634 | 0.908 | 0.281 | 0.097 | 0.085 | 0.140 |
| VG shadow raster | 5.425 | 5.248 | 4.885 | 3.594 | 2.600 | 3.004 |
| URP before VG raster | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.043 | 0.043 | 0.043 | 0.038 | 0.032 | 0.041 |
| VG cull main | 0.365 | 0.358 | 0.045 | 0.055 | 0.046 | 0.051 |
| VG raster SW main | 0.630 | 0.622 | 0.502 | 0.633 | 0.500 | 0.571 |
| VG raster HW main | 0.049 | 0.049 | 0.040 | 0.049 | 0.041 | 0.045 |
| VG HZB main | 0.125 | 0.123 | 0.117 | 0.124 | 0.121 | 0.119 |
| VG cull post | 0.011 | 0.012 | 0.011 | 0.012 | 0.010 | 0.011 |
| VG raster SW post | 0.005 | 0.005 | 0.004 | 0.005 | 0.004 | 0.005 |
| VG raster HW post | 0.004 | 0.004 | 0.003 | 0.004 | 0.003 | 0.003 |
| VG HZB post | 0.121 | 0.120 | 0.114 | 0.120 | 0.117 | 0.116 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG resolve | 0.185 | 0.185 | 0.158 | 0.180 | 0.155 | 0.169 |
| URP opaques, sky and the rest | 0.133 | 0.129 | 0.118 | 0.127 | 0.115 | 0.126 |
| **GPU total** | **7.75** | **7.83** | **6.36** | **5.06** | **3.84** | **4.43** |
| synchronized wall | 9.27 | 9.82 | 9.06 | 6.40 | 5.90 | 6.81 |
| camera clusters | 52,063 | 52,063 | 52,063 | 52,063 | 52,063 | 52,063 |
| camera triangles | 6,087,275 | 6,087,275 | 6,087,275 | 6,087,275 | 6,087,275 | 6,087,275 |
| shadow clusters | 138,866 | 138,866 | 138,866 | 92,636 | 78,437 | 78,437 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 0.213 % | 0.213 % | 0.213 % |

## test scene rocks, near

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks |
|---|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.028 | 0.023 | 0.030 | 0.021 | 0.021 | 0.016 |
| VG shadow cull | 0.897 | 0.891 | 0.258 | 0.113 | 0.110 | 0.104 |
| VG shadow raster | 5.926 | 5.645 | 5.263 | 3.137 | 3.627 | 2.767 |
| URP before VG raster | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.042 | 0.042 | 0.041 | 0.036 | 0.039 | 0.034 |
| VG cull main | 0.343 | 0.338 | 0.042 | 0.046 | 0.054 | 0.043 |
| VG raster SW main | 0.513 | 0.509 | 0.416 | 0.446 | 0.546 | 0.408 |
| VG raster HW main | 0.135 | 0.134 | 0.109 | 0.123 | 0.144 | 0.114 |
| VG HZB main | 0.126 | 0.128 | 0.122 | 0.120 | 0.126 | 0.123 |
| VG cull post | 0.012 | 0.012 | 0.009 | 0.012 | 0.012 | 0.011 |
| VG raster SW post | 0.005 | 0.005 | 0.004 | 0.004 | 0.005 | 0.004 |
| VG raster HW post | 0.004 | 0.004 | 0.003 | 0.003 | 0.004 | 0.003 |
| VG HZB post | 0.118 | 0.120 | 0.118 | 0.114 | 0.121 | 0.117 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG resolve | 0.189 | 0.187 | 0.160 | 0.171 | 0.192 | 0.156 |
| URP opaques, sky and the rest | 0.144 | 0.142 | 0.128 | 0.135 | 0.141 | 0.127 |
| **GPU total** | **8.48** | **8.18** | **6.71** | **4.48** | **5.14** | **4.03** |
| synchronized wall | 11.01 | 10.35 | 9.21 | 6.82 | 6.93 | 6.25 |
| camera clusters | 41,406 | 41,406 | 41,406 | 41,406 | 41,406 | 41,406 |
| camera triangles | 4,815,426 | 4,815,426 | 4,815,426 | 4,815,426 | 4,815,426 | 4,815,426 |
| shadow clusters | 146,672 | 146,672 | 146,672 | 91,529 | 84,410 | 84,410 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 0.468 % | 0.468 % | 0.468 % |

## jungle (showcase parts), authored camera

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks |
|---|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.005 | 0.005 | 0.006 | 0.007 | 0.005 | 0.007 |
| VG shadow cull | 0.850 | 0.817 | 0.811 | 0.775 | 0.373 | 0.542 |
| VG shadow raster | 33.464 | 33.371 | 32.112 | 24.103 | 13.183 | 8.668 |
| URP before VG raster | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.029 | 0.028 | 0.029 | 0.029 | 0.029 | 0.030 |
| VG cull main | 0.139 | 0.071 | 0.071 | 0.070 | 0.070 | 0.074 |
| VG raster SW main | 0.666 | 0.671 | 0.691 | 0.711 | 0.700 | 0.729 |
| VG raster HW main | 0.293 | 0.300 | 0.297 | 0.303 | 0.300 | 0.307 |
| VG HZB main | 0.122 | 0.121 | 0.121 | 0.122 | 0.123 | 0.120 |
| VG cull post | 0.017 | 0.017 | 0.016 | 0.016 | 0.016 | 0.016 |
| VG raster SW post | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 |
| VG raster HW post | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 |
| VG HZB post | 0.117 | 0.116 | 0.116 | 0.118 | 0.117 | 0.116 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG resolve | 0.209 | 0.211 | 0.210 | 0.211 | 0.210 | 0.215 |
| URP opaques, sky and the rest | 0.106 | 0.107 | 0.108 | 0.109 | 0.107 | 0.108 |
| **GPU total** | **36.02** | **35.84** | **34.60** | **26.58** | **15.24** | **10.94** |
| synchronized wall | 37.55 | 37.75 | 36.89 | 29.50 | 17.79 | 13.41 |
| camera clusters | 27,512 | 27,512 | 27,512 | 27,512 | 27,512 | 27,512 |
| camera triangles | 1,670,390 | 1,670,390 | 1,670,390 | 1,670,390 | 1,670,390 | 1,670,390 |
| shadow clusters | 901,537 | 901,537 | 901,537 | 677,815 | 369,814 | 369,814 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 1.008 % | 1.008 % | 1.008 % |

## jungle (showcase parts), pyramid

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks |
|---|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.014 | 0.013 | 0.010 | 0.009 | 0.010 | 0.010 |
| VG shadow cull | 3.350 | 3.378 | 2.091 | 2.009 | 1.267 | 1.169 |
| VG shadow raster | 82.485 | 83.048 | 82.955 | 71.297 | 27.204 | 16.976 |
| URP before VG raster | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.029 | 0.030 | 0.030 | 0.030 | 0.030 | 0.031 |
| VG cull main | 0.554 | 0.504 | 0.306 | 0.308 | 0.303 | 0.311 |
| VG raster SW main | 3.428 | 3.446 | 3.394 | 3.408 | 3.397 | 3.534 |
| VG raster HW main | 0.446 | 0.445 | 0.447 | 0.445 | 0.444 | 0.456 |
| VG HZB main | 0.120 | 0.127 | 0.125 | 0.126 | 0.126 | 0.126 |
| VG cull post | 0.029 | 0.028 | 0.028 | 0.028 | 0.029 | 0.028 |
| VG raster SW post | 0.005 | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 |
| VG raster HW post | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 |
| VG HZB post | 0.109 | 0.117 | 0.116 | 0.117 | 0.117 | 0.118 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG resolve | 0.401 | 0.383 | 0.390 | 0.390 | 0.388 | 0.389 |
| URP opaques, sky and the rest | 0.110 | 0.109 | 0.108 | 0.108 | 0.108 | 0.107 |
| **GPU total** | **91.08** | **91.64** | **90.01** | **78.28** | **33.43** | **23.26** |
| synchronized wall | 95.39 | 95.21 | 93.86 | 81.96 | 36.74 | 26.53 |
| camera clusters | 280,709 | 280,709 | 280,709 | 280,709 | 280,709 | 280,709 |
| camera triangles | 15,694,614 | 15,694,614 | 15,694,614 | 15,694,614 | 15,694,614 | 15,694,614 |
| shadow clusters | 2,159,619 | 2,159,619 | 2,159,619 | 1,914,057 | 734,056 | 734,056 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 0.558 % | 1.238 % | 1.238 % |

## jungle (showcase parts), aerial

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks |
|---|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.009 | 0.007 | 0.010 | 0.010 | 0.008 | 0.007 |
| VG shadow cull | 8.842 | 8.791 | 1.589 | 1.509 | 0.319 | 0.316 |
| VG shadow raster | 61.801 | 62.641 | 63.270 | 63.226 | 7.154 | 4.563 |
| URP before VG raster | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.032 | 0.032 | 0.031 | 0.031 | 0.034 | 0.035 |
| VG cull main | 7.478 | 7.176 | 0.656 | 0.653 | 0.630 | 0.677 |
| VG raster SW main | 7.024 | 7.021 | 6.730 | 6.718 | 6.789 | 6.947 |
| VG raster HW main | 0.055 | 0.053 | 0.054 | 0.054 | 0.056 | 0.056 |
| VG HZB main | 0.136 | 0.136 | 0.141 | 0.140 | 0.143 | 0.143 |
| VG cull post | 0.020 | 0.019 | 0.020 | 0.020 | 0.020 | 0.020 |
| VG raster SW post | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 |
| VG raster HW post | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 |
| VG HZB post | 0.116 | 0.114 | 0.117 | 0.118 | 0.118 | 0.118 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG resolve | 0.573 | 0.571 | 0.592 | 0.596 | 0.596 | 0.596 |
| URP opaques, sky and the rest | 0.109 | 0.111 | 0.110 | 0.111 | 0.112 | 0.113 |
| **GPU total** | **86.20** | **86.68** | **73.33** | **73.20** | **15.99** | **13.60** |
| synchronized wall | 90.01 | 90.44 | 76.98 | 76.68 | 18.77 | 16.18 |
| camera clusters | 1,111,275 | 1,111,275 | 1,111,275 | 1,111,275 | 1,111,275 | 1,111,275 |
| camera triangles | 55,588,786 | 55,588,786 | 55,588,786 | 55,588,786 | 55,588,786 | 55,588,786 |
| shadow clusters | 1,698,363 | 1,698,363 | 1,698,363 | 1,698,363 | 187,536 | 187,536 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 0.000 % | 0.000 % | 0.000 % |

## forest, canopy

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks | +root chain (all on) |
|---|---:|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.005 | 0.006 | 0.005 | 0.005 | 0.004 | 0.005 | 0.005 |
| VG shadow cull | 0.423 | 0.069 | 0.072 | 0.068 | 0.063 | 0.070 | 0.064 |
| VG shadow raster | 0.339 | 0.440 | 0.419 | 0.323 | 0.066 | 0.050 | 0.046 |
| URP before VG raster | 0.001 | 0.005 | 0.003 | 0.002 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.031 | 0.043 | 0.045 | 0.037 | 0.034 | 0.039 | 0.032 |
| VG cull main | 0.679 | 0.710 | 0.819 | 0.830 | 0.775 | 0.916 | 0.683 |
| VG raster SW main | 1.427 | 1.493 | 1.603 | 1.270 | 1.329 | 1.578 | 1.075 |
| VG raster HW main | 0.054 | 0.057 | 0.060 | 0.053 | 0.053 | 0.059 | 0.053 |
| VG HZB main | 0.130 | 0.132 | 0.125 | 0.131 | 0.130 | 0.127 | 0.133 |
| VG cull post | 0.028 | 0.028 | 0.029 | 0.027 | 0.028 | 0.029 | 0.032 |
| VG raster SW post | 0.004 | 0.005 | 0.005 | 0.004 | 0.004 | 0.005 | 0.004 |
| VG raster HW post | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 |
| VG HZB post | 0.115 | 0.114 | 0.106 | 0.117 | 0.116 | 0.113 | 0.118 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.002 | 0.001 |
| VG resolve | 0.224 | 0.228 | 0.231 | 0.215 | 0.215 | 0.227 | 0.216 |
| URP opaques, sky and the rest | 0.108 | 0.110 | 0.112 | 0.104 | 0.106 | 0.109 | 0.108 |
| **GPU total** | **3.57** | **3.44** | **3.64** | **3.19** | **2.93** | **3.33** | **2.57** |
| synchronized wall | 4.99 | 5.10 | 5.23 | 4.98 | 4.60 | 5.18 | 3.57 |
| camera clusters | 139,731 | 139,731 | 139,731 | 139,731 | 139,731 | 139,731 | 131,005 |
| camera triangles | 8,657,371 | 8,657,371 | 8,657,371 | 8,657,371 | 8,657,371 | 8,657,371 | 3,697,751 |
| shadow clusters | 9,663 | 9,663 | 9,663 | 9,413 | 1,648 | 1,648 | 1,648 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 0.000 % | 0.000 % | 0.000 % | 0.727 % |

## forest, eye height

| pass (ms) | baseline | +instance spheres | +LOD range | +shadow LOD floor | +receiver culling | +shadow chunks | +root chain (all on) |
|---|---:|---:|---:|---:|---:|---:|---:|
| URP shadow casters | 0.005 | 0.005 | 0.005 | 0.005 | 0.004 | 0.004 | 0.005 |
| VG shadow cull | 0.452 | 0.065 | 0.074 | 0.074 | 0.068 | 0.068 | 0.074 |
| VG shadow raster | 0.572 | 0.546 | 0.552 | 0.541 | 0.266 | 0.161 | 0.196 |
| URP before VG raster | 0.002 | 0.003 | 0.004 | 0.006 | 0.001 | 0.001 | 0.001 |
| VG clear | 0.030 | 0.043 | 0.041 | 0.041 | 0.041 | 0.037 | 0.044 |
| VG cull main | 0.297 | 0.252 | 0.250 | 0.248 | 0.249 | 0.246 | 0.249 |
| VG raster SW main | 0.194 | 0.193 | 0.183 | 0.186 | 0.181 | 0.202 | 0.189 |
| VG raster HW main | 0.162 | 0.170 | 0.164 | 0.165 | 0.164 | 0.168 | 0.167 |
| VG HZB main | 0.120 | 0.117 | 0.127 | 0.121 | 0.117 | 0.126 | 0.124 |
| VG cull post | 0.140 | 0.150 | 0.143 | 0.142 | 0.149 | 0.143 | 0.146 |
| VG raster SW post | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 | 0.004 |
| VG raster HW post | 0.003 | 0.004 | 0.003 | 0.003 | 0.003 | 0.003 | 0.003 |
| VG HZB post | 0.116 | 0.116 | 0.121 | 0.119 | 0.118 | 0.122 | 0.122 |
| URP between VG raster and resolve | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 | 0.001 |
| VG resolve | 0.182 | 0.184 | 0.173 | 0.183 | 0.181 | 0.181 | 0.178 |
| URP opaques, sky and the rest | 0.095 | 0.097 | 0.107 | 0.100 | 0.097 | 0.096 | 0.096 |
| **GPU total** | **2.38** | **1.95** | **1.95** | **1.94** | **1.64** | **1.56** | **1.60** |
| synchronized wall | 3.52 | 3.10 | 2.95 | 3.15 | 2.79 | 2.59 | 2.68 |
| camera clusters | 8,770 | 8,770 | 8,770 | 8,770 | 8,770 | 8,770 | 8,770 |
| camera triangles | 505,770 | 505,770 | 505,770 | 505,770 | 505,770 | 505,770 | 505,770 |
| shadow clusters | 16,751 | 16,751 | 16,751 | 15,927 | 8,659 | 8,659 | 8,659 |
| pixels that differ | 0.000 % | 0.000 % | 0.000 % | 0.009 % | 0.009 % | 0.009 % | 0.009 % |

## forest + 4.75M off-screen instances, canopy

| pass (ms) | baseline | +root chain (all on) |
|---|---:|---:|
| URP shadow casters | 0.005 | 0.006 |
| VG shadow cull | 7.139 | 0.986 |
| VG shadow raster | 0.317 | 0.078 |
| URP before VG raster | 0.001 | 0.002 |
| VG clear | 0.029 | 0.048 |
| VG cull main | 4.134 | 1.105 |
| VG raster SW main | 1.415 | 1.042 |
| VG raster HW main | 0.055 | 0.057 |
| VG HZB main | 0.125 | 0.121 |
| VG cull post | 0.030 | 0.037 |
| VG raster SW post | 0.005 | 0.004 |
| VG raster HW post | 0.003 | 0.003 |
| VG HZB post | 0.114 | 0.106 |
| URP between VG raster and resolve | 0.001 | 0.001 |
| VG resolve | 0.226 | 0.237 |
| URP opaques, sky and the rest | 0.108 | 0.114 |
| **GPU total** | **13.71** | **3.95** |
| synchronized wall | 16.13 | 6.27 |
| camera clusters | 139,731 | 131,005 |
| camera triangles | 8,657,371 | 3,697,751 |
| shadow clusters | 9,663 | 1,648 |
| pixels that differ | 0.000 % | 0.727 % |

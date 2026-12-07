# Calibration of the surrogate

Logs: selftest_0.csv, selftest_1.csv, selftest_2.csv, selftest_3.csv, selftest_4.csv, ...

| Statistic | C | Surrogate | Surrogate std | Difference | Verdict |
| --- | ---: | ---: | ---: | ---: | --- |
| wait_CHECKIN | 5.2626 | 5.7423 | 1.3543 | -0.4796 | agrees |
| wait_PASSPORT | 1.8649 | 1.8155 | 0.1952 | +0.0494 | agrees |
| wait_SECURITY | 0.0748 | 0.0727 | 0.0116 | +0.0021 | agrees |
| wait_BOARDING | 5.5541 | 5.6340 | 0.4991 | -0.0799 | agrees |
| missed_checkin | 0.0255 | 0.0231 | 0.0147 | +0.0023 | agrees |
| missed_gate | 0.0353 | 0.0371 | 0.0231 | -0.0018 | agrees |
| length_CHECKIN | 4.0131 | 4.3377 | 1.3948 | -0.3246 | reported |
| length_PASSPORT | 1.2889 | 1.2592 | 0.2319 | +0.0297 | reported |
| length_SECURITY | 0.0519 | 0.0506 | 0.0115 | +0.0013 | reported |
| length_BOARDING | 3.6913 | 3.7532 | 0.6249 | -0.0619 | reported |
| longest_CHECKIN | 5.3500 | 5.4255 | 1.3143 | -0.0755 | reported |
| longest_PASSPORT | 1.7500 | 1.6102 | 0.5894 | +0.1398 | reported |
| longest_SECURITY | 1.0000 | 1.0000 | 0.0000 | +0.0000 | reported |
| longest_BOARDING | 41.7000 | 41.3927 | 5.0524 | +0.3073 | reported |

Result: **agrees**

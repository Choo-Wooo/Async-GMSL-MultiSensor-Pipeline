# SV Recorder — 실행 가능한 테스트 명세서 (Living Documentation)

> [!NOTE]
> 이 문서는 `tools/gen_gtest_docs.py`가 GoogleTest `--gtest_output=json` 실측 결과로 **자동 생성**합니다. 직접 수정하지 말고 `bash tools/run_gtest_docs.sh`로 재생성하세요. 명세는 각 테스트의 `RecordProperty(spec_*)` 주석에서, 상태·시간·지표는 실제 실행에서 옵니다.

![tests: 242/243 passed](https://img.shields.io/badge/tests-242%2F243%20passed-brightgreen) ![REQ: 7/7 covered](https://img.shields.io/badge/REQ-7%2F7%20covered-brightgreen) ![INV: 7/7 covered](https://img.shields.io/badge/INV-7%2F7%20covered-brightgreen) ![variants: Release + ASan+UBSan + Clang TSan](https://img.shields.io/badge/variants-Release%20%2B%20ASan%2BUBSan%20%2B%20Clang%20TSan-blue)

## 1. 실행 요약

| 항목 | 값 |
|---|---|
| 생성 시각 (UTC) | `2026-12-13T06:06:06Z` |
| Git | `8d31dd45c059` (main) · 커밋되지 않은 변경 있음 |
| 생성 환경 | Linux 6.18.58.1-microsoft-standard-WSL2 · x86_64 · Python 3.10.12 |
| build_root | /home/wooch/build/sv-recorder |
| release compiler | c++ (Ubuntu 11.4.0-1ubuntu1~22.04.4) 11.4.0 |
| asan-ubsan compiler | c++ (Ubuntu 11.4.0-1ubuntu1~22.04.4) 11.4.0 |
| tsan compiler | Ubuntu clang version 14.0.0-1ubuntu1.1 |
| 테스트 바이너리 / 스위트 / 케이스 | 20 / 65 / 243 |
| Release 결과 | ✅ PASS 242 · ❌ FAIL 0 · ⏭️ SKIP 1 · ⏸️ DISABLED 0 |
| 요구사항 / 불변식 커버리지 | REQ 7/7 · INV 7/7 |

### 1.1 빌드 변형 실행 매트릭스

| 변형 | 바이너리 | 케이스 | ✅ PASS | ❌ FAIL | ⏭️ SKIP | ⏸️ DISABLED | 합계 시간 (s) | 판정 |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| Release | 20 | 243 | 242 | 0 | 1 | 0 | 45.09 | ✅ GREEN |
| ASan+UBSan | 20 | 243 | 237 | 0 | 6 | 0 | 40.33 | ✅ GREEN |
| Clang TSan | 14 | 195 | 195 | 0 | 0 | 0 | 31.03 | ✅ GREEN |

<details><summary>바이너리별 결과</summary>

| 바이너리 | Release | ASan+UBSan | Clang TSan |
|---|---|---|---|
| `sv_integration_bench` | ✅ 6/6 | ✅ 6/6 | — |
| `sv_integration_core` | ✅ 10/10 | ✅ 10/10 | ✅ 10/10 |
| `sv_integration_cuda_nvenc` | ✅ 5/5 | ✅ 0/5 | — |
| `sv_integration_ffmpeg` | ✅ 5/5 | ✅ 5/5 | — |
| `sv_integration_gstreamer` | ✅ 8/8 | ✅ 8/8 | — |
| `sv_integration_media` | ✅ 13/13 | ✅ 13/13 | — |
| `sv_integration_net` | ✅ 10/11 | ✅ 10/11 | — |
| `sv_unit_bounded_queue` | ✅ 16/16 | ✅ 16/16 | ✅ 16/16 |
| `sv_unit_buffer_pool` | ✅ 8/8 | ✅ 8/8 | ✅ 8/8 |
| `sv_unit_encode_fanout` | ✅ 14/14 | ✅ 14/14 | ✅ 14/14 |
| `sv_unit_frame_payload_and_pool_bench` | ✅ 6/6 | ✅ 6/6 | ✅ 6/6 |
| `sv_unit_gmock_interactions` | ✅ 5/5 | ✅ 5/5 | ✅ 5/5 |
| `sv_unit_lsp_contracts` | ✅ 14/14 | ✅ 14/14 | ✅ 14/14 |
| `sv_unit_recording_policy` | ✅ 5/5 | ✅ 5/5 | ✅ 5/5 |
| `sv_unit_segment_writer_and_sensors` | ✅ 22/22 | ✅ 22/22 | ✅ 22/22 |
| `sv_unit_session_and_controller` | ✅ 42/42 | ✅ 42/42 | ✅ 42/42 |
| `sv_unit_session_status_batch` | ✅ 2/2 | ✅ 2/2 | ✅ 2/2 |
| `sv_unit_spsc_and_batch_bench` | ✅ 9/9 | ✅ 9/9 | ✅ 9/9 |
| `sv_unit_sync_and_assembler` | ✅ 27/27 | ✅ 27/27 | ✅ 27/27 |
| `sv_unit_time_and_clock` | ✅ 15/15 | ✅ 15/15 | ✅ 15/15 |

</details>

## 2. 요구사항 추적표 (Requirement Traceability Matrix)

과제 원문 §3 요구사항(`REQ-3.1`~`REQ-3.7`)마다 이를 검증하는 GTest 케이스와 Release 통과 수를 자동 집계합니다.

| ID | 요구사항 명세 | 검증 GTest 케이스 | 통과 / 전체 | 상태 |
|---|---|---|---:|---|
| **REQ-3.1** | **입력 추상화**<br>IVideoSource(File/Webcam/NetworkStream) · ISensorSource(Csv/Simulated mt19937) 인터페이스와 구현 | ✅ [`PreloadedSource.LoopsPreloadedFramesWithOriginalBarcodesAndNewEpochs`](#t-sv-integration-bench-preloadedsource-loopspreloadedframeswithoriginalbarcodesandnewepochs)<br>✅ [`SensorSourcesIntegration.CsvSkipsMalformedRowsWithLineDiagnostics`](#t-sv-integration-core-sensorsourcesintegration-csvskipsmalformedrowswithlinediagnostics)<br>✅ [`SensorSourcesIntegration.CsvAcceptsMeasurementOnlySchema`](#t-sv-integration-core-sensorsourcesintegration-csvacceptsmeasurementonlyschema)<br>✅ [`SensorSourcesIntegration.SimulatedSensorIsDeterministicPerSeed`](#t-sv-integration-core-sensorsourcesintegration-simulatedsensorisdeterministicperseed)<br>✅ [`CudaNvenc.CudaSourceProducesGpuHwFrameWithoutCpuLease`](#t-sv-integration-cuda-nvenc-cudanvenc-cudasourceproducesgpuhwframewithoutcpulease)<br>✅ [`CudaNvenc.CudaNvencFourChannelSessionEndToEndPassesInspectRun`](#t-sv-integration-cuda-nvenc-cudanvenc-cudanvencfourchannelsessionendtoendpassesinspectrun)<br>✅ [`FfmpegAvailability.Linked`](#t-sv-integration-ffmpeg-ffmpegavailability-linked)<br>✅ [`FfmpegBackend.MjpegMetadataPoolPressureAndStop`](#t-sv-integration-ffmpeg-ffmpegbackend-mjpegmetadatapoolpressureandstop)<br>✅ [`FfmpegBackend.DelayedFramesAndSixEpochs`](#t-sv-integration-ffmpeg-ffmpegbackend-delayedframesandsixepochs)<br>✅ [`FfmpegBackend.InvalidInputs`](#t-sv-integration-ffmpeg-ffmpegbackend-invalidinputs)<br>✅ [`FfmpegBackend.ThreeChannel1080pSession`](#t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession)<br>✅ [`GStreamerBackend.Available`](#t-sv-integration-gstreamer-gstreamerbackend-available)<br>✅ [`GStreamerBackend.ThreeChannelSession`](#t-sv-integration-gstreamer-gstreamerbackend-threechannelsession)<br>✅ [`GStreamerFile.SimulationContract`](#t-sv-integration-gstreamer-gstreamerfile-simulationcontract)<br>✅ [`GStreamerFile.FiniteStream`](#t-sv-integration-gstreamer-gstreamerfile-finitestream)<br>✅ [`GStreamerFile.RejectsDimensionMismatch`](#t-sv-integration-gstreamer-gstreamerfile-rejectsdimensionmismatch)<br>✅ [`GStreamerFile.ReportsDecodeFailure`](#t-sv-integration-gstreamer-gstreamerfile-reportsdecodefailure)<br>✅ [`GStreamerFile.RequestCancellation`](#t-sv-integration-gstreamer-gstreamerfile-requestcancellation)<br>✅ [`GStreamerFile.RewindPreservesPixels`](#t-sv-integration-gstreamer-gstreamerfile-rewindpreservespixels)<br>✅ [`LatestFrameGrabberIntegration.TraitsReportHostObservationWithoutExposureVerification`](#t-sv-integration-media-latestframegrabberintegration-traitsreporthostobservationwithoutexposureverification)<br>✅ [`LatestFrameGrabberIntegration.EmptySlotYieldsMissing`](#t-sv-integration-media-latestframegrabberintegration-emptyslotyieldsmissing)<br>✅ [`LatestFrameGrabberIntegration.DeliversLatestFrameOnceAndNeverRepeatsIt`](#t-sv-integration-media-latestframegrabberintegration-deliverslatestframeonceandneverrepeatsit)<br>✅ [`LatestFrameGrabberIntegration.OverwritesUnconsumedFramesAndServesTheNewest`](#t-sv-integration-media-latestframegrabberintegration-overwritesunconsumedframesandservesthenewest)<br>✅ [`LatestFrameGrabberIntegration.ExpiresFramesOlderThanTwoPeriods`](#t-sv-integration-media-latestframegrabberintegration-expiresframesolderthantwoperiods)<br>✅ [`LatestFrameGrabberIntegration.StopReleasesBlockedReaderAndGrabberPromptly`](#t-sv-integration-media-latestframegrabberintegration-stopreleasesblockedreaderandgrabberpromptly)<br>✅ [`FileSourceIntegration.LoopIncrementsEpochResetsSeqAndKeepsOriginalBarcode`](#t-sv-integration-media-filesourceintegration-loopincrementsepochresetsseqandkeepsoriginalbarcode)<br>✅ [`FileSourceIntegration.WithoutLoopEndsWithEof`](#t-sv-integration-media-filesourceintegration-withoutloopendswitheof)<br>✅ [`FileSourceIntegration.LoopRewindPreservesFrameZeroPixelsAcrossEpochs`](#t-sv-integration-media-filesourceintegration-looprewindpreservesframezeropixelsacrossepochs)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`BufferPool.CapacityAndSlotSize`](#t-sv-unit-buffer-pool-bufferpool-capacityandslotsize)<br>✅ [`FramePayload.LeaseOrLastHardwareOwner`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-leaseorlasthardwareowner)<br>✅ [`FramePayload.QueueDrainAndAbort`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-queuedrainandabort)<br>✅ [`FramePayload.FanoutDrainAndAbort`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-fanoutdrainandabort)<br>✅ [`FramePayload.DmaBufDescriptorLifetime`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-dmabufdescriptorlifetime)<br>✅ [`FramePayload.ChannelBounds`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-channelbounds)<br>✅ [`BufferPoolBench.FixedPoolVsPerFrameDynamicAlloc1080pI420`](#t-sv-unit-frame-payload-and-pool-bench-bufferpoolbench-fixedpoolvsperframedynamicalloc1080pi420)<br>✅ [`VideoSourceContract/FakeVideoSource.TraitsAreValidAndStable`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-traitsarevalidandstable)<br>✅ [`VideoSourceContract/FakeVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-successfulreadyieldsfulli420framefortherequestedtick)<br>✅ [`VideoSourceContract/FakeVideoSource.RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-requeststopisidempotentandreadneverblocks)<br>✅ [`VideoSourceContract/FakeVideoSource.PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-poolexhaustionyieldsmissingwithoutblocking)<br>✅ [`VideoSourceContract/SyntheticVideoSource.TraitsAreValidAndStable`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-traitsarevalidandstable)<br>✅ [`VideoSourceContract/SyntheticVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-successfulreadyieldsfulli420framefortherequestedtick)<br>✅ [`VideoSourceContract/SyntheticVideoSource.RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-requeststopisidempotentandreadneverblocks)<br>✅ [`VideoSourceContract/SyntheticVideoSource.PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-poolexhaustionyieldsmissingwithoutblocking)<br>✅ [`SensorSourceContract/FakeSensorSource.ValidSamplesAreFiniteAndTimeIsMonotone`](#t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-validsamplesarefiniteandtimeismonotone)<br>✅ [`SensorSourceContract/FakeSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-endofstreamisstickyorrepeatedreadsstaystable)<br>✅ [`SensorSourceContract/CsvSensorSource.ValidSamplesAreFiniteAndTimeIsMonotone`](#t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-validsamplesarefiniteandtimeismonotone)<br>✅ [`SensorSourceContract/CsvSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-endofstreamisstickyorrepeatedreadsstaystable)<br>✅ [`SensorSourceContract/SimulatedSensorSource.ValidSamplesAreFiniteAndTimeIsMonotone`](#t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-validsamplesarefiniteandtimeismonotone)<br>✅ [`SensorSourceContract/SimulatedSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-endofstreamisstickyorrepeatedreadsstaystable)<br>✅ [`RecordingPolicy.CudaRequiresDirectDecodeAndNvenc`](#t-sv-unit-recording-policy-recordingpolicy-cudarequiresdirectdecodeandnvenc)<br>✅ [`RecordingPolicy.SessionUsesHardwareClockAndOnlyAllocatesNeededPools`](#t-sv-unit-recording-policy-recordingpolicy-sessionuseshardwareclockandonlyallocatesneededpools)<br>✅ [`CsvSensorSource.SkipsMalformedRowAndKeepsNextValidValue`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-skipsmalformedrowandkeepsnextvalidvalue)<br>✅ [`CsvSensorSource.RejectsShortRowsAndTimeGoingBackwards`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-rejectsshortrowsandtimegoingbackwards)<br>✅ [`CsvSensorSource.AcceptsFourMeasurementColumns`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-acceptsfourmeasurementcolumns)<br>✅ [`CsvSensorSource.MissingFileIsReportedNotSilentlyEmpty`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-missingfileisreportednotsilentlyempty)<br>✅ [`SimulatedSensorSource.FixedSeedIsReproducible`](#t-sv-unit-segment-writer-and-sensors-simulatedsensorsource-fixedseedisreproducible)<br>✅ [`SpscRing.TransfersOnlyOnSuccess`](#t-sv-unit-spsc-and-batch-bench-spscring-transfersonlyonsuccess) | 58 / 58 | ✅ COVERED |
| **REQ-3.2** | **비동기 파이프라인 &amp; 동기화**<br>캡처→인코딩→저장 Producer–Consumer, mutex/condition_variable, future/promise 종료·예외 전파, steady_clock 타임스탬프, 채널 간 ≤ 2 ms, 동기화 확인 API·로그 | ✅ [`NullSink.DrivesSessionToCompletionWithoutCommits`](#t-sv-integration-bench-nullsink-drivessessiontocompletionwithoutcommits)<br>✅ [`BarcodeContract.ReferenceCodecMatchesPythonTool`](#t-sv-integration-core-barcodecontract-referencecodecmatchespythontool)<br>✅ [`BarcodeContract.DrawBarcodeMatchesContractLayoutAndDecodes`](#t-sv-integration-core-barcodecontract-drawbarcodematchescontractlayoutanddecodes)<br>✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned)<br>✅ [`CorePipelineE2E.BackToBackSessionsOnSharedBoardStartClean`](#t-sv-integration-core-corepipelinee2e-backtobacksessionsonsharedboardstartclean)<br>✅ [`FfmpegBackend.ThreeChannel1080pSession`](#t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession)<br>✅ [`LatestFrameGrabberIntegration.TraitsReportHostObservationWithoutExposureVerification`](#t-sv-integration-media-latestframegrabberintegration-traitsreporthostobservationwithoutexposureverification)<br>✅ [`LatestFrameGrabberIntegration.EmptySlotYieldsMissing`](#t-sv-integration-media-latestframegrabberintegration-emptyslotyieldsmissing)<br>✅ [`LatestFrameGrabberIntegration.DeliversLatestFrameOnceAndNeverRepeatsIt`](#t-sv-integration-media-latestframegrabberintegration-deliverslatestframeonceandneverrepeatsit)<br>✅ [`LatestFrameGrabberIntegration.OverwritesUnconsumedFramesAndServesTheNewest`](#t-sv-integration-media-latestframegrabberintegration-overwritesunconsumedframesandservesthenewest)<br>✅ [`LatestFrameGrabberIntegration.ExpiresFramesOlderThanTwoPeriods`](#t-sv-integration-media-latestframegrabberintegration-expiresframesolderthantwoperiods)<br>✅ [`LatestFrameGrabberIntegration.StopReleasesBlockedReaderAndGrabberPromptly`](#t-sv-integration-media-latestframegrabberintegration-stopreleasesblockedreaderandgrabberpromptly)<br>✅ [`MediaSessionE2E.PreserveCommitsDecodableSurvivorsAndStrictDropsAll`](#t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`GMockSessionInteraction.CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish`](#t-sv-unit-gmock-interactions-gmocksessioninteraction-cleanshutdownordersencodeflushendofstreamthenfinish)<br>✅ [`Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/EncoderThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-encoderthrows)<br>✅ [`Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/SourceThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-sourcethrows)<br>✅ [`RecordingPolicy.SessionUsesHardwareClockAndOnlyAllocatesNeededPools`](#t-sv-unit-recording-policy-recordingpolicy-sessionuseshardwareclockandonlyallocatesneededpools)<br>✅ [`FrameSetAssembler.HardwareUsesCommonTimestampsOrFallsBackForWholeSet`](#t-sv-unit-recording-policy-framesetassembler-hardwareusescommontimestampsorfallsbackforwholeset)<br>✅ [`FrameSetAssembler.PreserveExcludesLateAndMissingChannelsAndChecksSurvivors`](#t-sv-unit-recording-policy-framesetassembler-preserveexcludeslateandmissingchannelsandcheckssurvivors)<br>✅ [`Session.RunsToTickLimitAndDrains`](#t-sv-unit-session-and-controller-session-runstoticklimitanddrains)<br>✅ [`Session.RequestStopDrainsAndFinalizes`](#t-sv-unit-session-and-controller-session-requeststopdrainsandfinalizes)<br>✅ [`FrameSetAssembler.OffsetBoundaryAtPlusMinusOneNanosecond`](#t-sv-unit-sync-and-assembler-framesetassembler-offsetboundaryatplusminusonenanosecond)<br>✅ [`FrameSetAssembler.CustomMaxOffset`](#t-sv-unit-sync-and-assembler-framesetassembler-custommaxoffset)<br>✅ [`FrameSetAssembler.AcceptedSetCarriesOneJobPerChannel`](#t-sv-unit-sync-and-assembler-framesetassembler-acceptedsetcarriesonejobperchannel)<br>✅ [`FrameSetAssembler.DroppedSetReturnsEveryLease`](#t-sv-unit-sync-and-assembler-framesetassembler-droppedsetreturnseverylease)<br>✅ [`FrameSetAssembler.AbsentInputIsTimeout`](#t-sv-unit-sync-and-assembler-framesetassembler-absentinputistimeout)<br>✅ [`FrameSetAssembler.PublishPastDeadlineIsTimeout`](#t-sv-unit-sync-and-assembler-framesetassembler-publishpastdeadlineistimeout)<br>✅ [`FrameSetAssembler.ReasonPriorityTimeoutMissingOffset`](#t-sv-unit-sync-and-assembler-framesetassembler-reasonprioritytimeoutmissingoffset)<br>✅ [`FrameSetAssembler.NeverReportsOverloadItself`](#t-sv-unit-sync-and-assembler-framesetassembler-neverreportsoverloaditself)<br>✅ [`CommonTraits.PromotesOnlyWhenAllChannelsShareDomainAndEvent`](#t-sv-unit-sync-and-assembler-commontraits-promotesonlywhenallchannelssharedomainandevent)<br>✅ [`CommonTraits.PartialHardwareChannelsAreNotPromoted`](#t-sv-unit-sync-and-assembler-commontraits-partialhardwarechannelsarenotpromoted)<br>✅ [`CommonTraits.DomainOrEventMismatchBlocksPromotion`](#t-sv-unit-sync-and-assembler-commontraits-domainoreventmismatchblockspromotion)<br>✅ [`CommonTraits.SourceClockPromotionFollowsTheSameRule`](#t-sv-unit-sync-and-assembler-commontraits-sourceclockpromotionfollowsthesamerule)<br>✅ [`CommonTraits.UniformBasesAreKept`](#t-sv-unit-sync-and-assembler-commontraits-uniformbasesarekept)<br>✅ [`SyncMonitor.LocksOnThirtiethConsecutivePass`](#t-sv-unit-sync-and-assembler-syncmonitor-locksonthirtiethconsecutivepass)<br>✅ [`SyncMonitor.OverloadCountsAsSyncPass`](#t-sv-unit-sync-and-assembler-syncmonitor-overloadcountsassyncpass)<br>✅ [`SyncMonitor.FailureInterruptsLockStreak`](#t-sv-unit-sync-and-assembler-syncmonitor-failureinterruptslockstreak)<br>✅ [`SyncMonitor.UnlocksOnThirdConsecutiveFailure`](#t-sv-unit-sync-and-assembler-syncmonitor-unlocksonthirdconsecutivefailure)<br>✅ [`SyncMonitor.PassBetweenFailuresResetsUnlockCount`](#t-sv-unit-sync-and-assembler-syncmonitor-passbetweenfailuresresetsunlockcount)<br>✅ [`SyncMonitor.StopUnlocksImmediately`](#t-sv-unit-sync-and-assembler-syncmonitor-stopunlocksimmediately)<br>✅ [`SyncMonitor.ExpiryUnlocksWithoutFreshSamples`](#t-sv-unit-sync-and-assembler-syncmonitor-expiryunlockswithoutfreshsamples)<br>✅ [`SyncMonitor.GenerationChangeUnlocksAndRequiresNewStreak`](#t-sv-unit-sync-and-assembler-syncmonitor-generationchangeunlocksandrequiresnewstreak)<br>✅ [`SyncMonitor.MaxAndP99IncludeOffsetViolations`](#t-sv-unit-sync-and-assembler-syncmonitor-maxandp99includeoffsetviolations)<br>✅ [`SyncMonitor.BoundsOffsetStorageAndKeepsViolationsAfterPromotion`](#t-sv-unit-sync-and-assembler-syncmonitor-boundsoffsetstorageandkeepsviolationsafterpromotion)<br>✅ [`SyncMonitor.HistogramUsesNearestRankAcrossCoarseAndOverflowBuckets`](#t-sv-unit-sync-and-assembler-syncmonitor-histogramusesnearestrankacrosscoarseandoverflowbuckets)<br>✅ [`SyncMonitor.ReportsSourceTraits`](#t-sv-unit-sync-and-assembler-syncmonitor-reportssourcetraits)<br>✅ [`SyncMonitor.EmptyMonitorIsUnlockedAndConsistent`](#t-sv-unit-sync-and-assembler-syncmonitor-emptymonitorisunlockedandconsistent)<br>✅ [`Accounting.IdentityHoldsAcrossEveryVerdict`](#t-sv-unit-sync-and-assembler-accounting-identityholdsacrosseveryverdict)<br>✅ [`TickSchedule.IntegerRatesAreExact`](#t-sv-unit-time-and-clock-tickschedule-integerratesareexact)<br>✅ [`TickSchedule.NtscRateFloorsWithoutDrift`](#t-sv-unit-time-and-clock-tickschedule-ntscratefloorswithoutdrift)<br>✅ [`TickSchedule.LargeTicksDoNotOverflowIntermediateProducts`](#t-sv-unit-time-and-clock-tickschedule-largeticksdonotoverflowintermediateproducts)<br>✅ [`TickSchedule.TargetIsOffsetFromT0`](#t-sv-unit-time-and-clock-tickschedule-targetisoffsetfromt0)<br>✅ [`SegmentClock.VideoSegmentsUseScheduledTargetForNtsc`](#t-sv-unit-time-and-clock-segmentclock-videosegmentsusescheduledtargetforntsc)<br>✅ [`SegmentClock.VideoAndSensorShareOneBoundaryFunction`](#t-sv-unit-time-and-clock-segmentclock-videoandsensorshareoneboundaryfunction)<br>✅ [`RelativeNs.SignedDifference`](#t-sv-unit-time-and-clock-relativens-signeddifference) | 59 / 59 | ✅ COVERED |
| **REQ-3.3** | **인코딩 &amp; 저장**<br>libx264 H.264 인코딩, 타임스탬프 검증 후 인코딩, 설정 간격마다 새 파일, std::filesystem 경로 관리 | ✅ [`RawEncoder.OutputIsExactI420Frames320x240`](#t-sv-integration-bench-rawencoder-outputisexacti420frames320x240)<br>✅ [`RawEncoder.OutputIsExactI420Frames1920x1080`](#t-sv-integration-bench-rawencoder-outputisexacti420frames1920x1080)<br>✅ [`NullSink.ConsumesLargeMixedEventStreamWithoutThrowing`](#t-sv-integration-bench-nullsink-consumeslargemixedeventstreamwithoutthrowing)<br>✅ [`NullSink.AbortIsSafeAtAnyPoint`](#t-sv-integration-bench-nullsink-abortissafeatanypoint)<br>✅ [`NullSink.DrivesSessionToCompletionWithoutCommits`](#t-sv-integration-bench-nullsink-drivessessiontocompletionwithoutcommits)<br>✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned)<br>✅ [`CudaNvenc.NvencH264ZeroCopySegmentSwitchForcesIdrAndStandaloneHeaders`](#t-sv-integration-cuda-nvenc-cudanvenc-nvench264zerocopysegmentswitchforcesidrandstandaloneheaders)<br>✅ [`CudaNvenc.NvencHevcZeroCopyProducesValidAnnexBIdr`](#t-sv-integration-cuda-nvenc-cudanvenc-nvenchevczerocopyproducesvalidannexbidr)<br>✅ [`CudaNvenc.NvencAcceptsCpuI420`](#t-sv-integration-cuda-nvenc-cudanvenc-nvencacceptscpui420)<br>✅ [`CudaNvenc.CudaNvencFourChannelSessionEndToEndPassesInspectRun`](#t-sv-integration-cuda-nvenc-cudanvenc-cudanvencfourchannelsessionendtoendpassesinspectrun)<br>✅ [`FfmpegBackend.ThreeChannel1080pSession`](#t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession)<br>✅ [`GStreamerBackend.ThreeChannelSession`](#t-sv-integration-gstreamer-gstreamerbackend-threechannelsession)<br>✅ [`X264Encoder.SegmentSwitchForcesIdrAndCopiesNals320x240`](#t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals320x240)<br>✅ [`X264Encoder.SegmentSwitchForcesIdrAndCopiesNals1920x1080`](#t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals1920x1080)<br>✅ [`MediaSessionE2E.PreserveCommitsDecodableSurvivorsAndStrictDropsAll`](#t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`EncodeFanout.AdmitsWholeSetAndKeepsPerChannelFifo`](#t-sv-unit-encode-fanout-encodefanout-admitswholesetandkeepsperchannelfifo)<br>✅ [`EncodeFanout.OneSaturatedChannelRejectsWholeSetWithoutTouchingOthers`](#t-sv-unit-encode-fanout-encodefanout-onesaturatedchannelrejectswholesetwithouttouchingothers)<br>✅ [`EncodeFanout.CloseDrainsThenEnds`](#t-sv-unit-encode-fanout-encodefanout-closedrainsthenends)<br>✅ [`EncodeFanout.AbortDiscardsQueuedJobs`](#t-sv-unit-encode-fanout-encodefanout-abortdiscardsqueuedjobs)<br>✅ [`CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-close)<br>✅ [`CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-abort)<br>✅ [`CloseAndAbort/FanoutShutdown.ShutdownIsIdempotent/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-close)<br>✅ [`CloseAndAbort/FanoutShutdown.ShutdownIsIdempotent/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-abort)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth1)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth3)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth8)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth1)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth3)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth8)<br>✅ [`GMockSessionInteraction.CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish`](#t-sv-unit-gmock-interactions-gmocksessioninteraction-cleanshutdownordersencodeflushendofstreamthenfinish)<br>✅ [`Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/EncoderThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-encoderthrows)<br>✅ [`Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/SourceThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-sourcethrows)<br>✅ [`EncodeFanout.PartialAdmissionIsAtomicAcrossSelectedChannels`](#t-sv-unit-recording-policy-encodefanout-partialadmissionisatomicacrossselectedchannels)<br>✅ [`SegmentWriterTest.WatermarksCommitSegmentAtomically`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-watermarkscommitsegmentatomically)<br>✅ [`SegmentWriterTest.CommitCallbackSeesFinalManifestAndClosedFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-commitcallbackseesfinalmanifestandclosedfiles)<br>✅ [`SegmentWriterTest.UnreadablePartDirectoryBlocksSyncAndPublication`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-unreadablepartdirectoryblockssyncandpublication)<br>✅ [`SegmentWriterTest.StrictStillRequiresEveryTrackForAcceptedTicks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-strictstillrequireseverytrackforacceptedticks)<br>✅ [`SegmentWriterTest.PreserveCountsPartialSetsOnceAndIndexesOnlyAvailableTracks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preservecountspartialsetsonceandindexesonlyavailabletracks)<br>✅ [`SegmentWriterTest.PreserveRejectsEncodedMissingChannel`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsencodedmissingchannel)<br>✅ [`SegmentWriterTest.PreserveRejectsSwappedTicksWithEqualTrackCounts`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsswappedtickswithequaltrackcounts)<br>✅ [`SegmentWriterTest.FinishCommitsShortLastSegment`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishcommitsshortlastsegment)<br>✅ [`SegmentWriterTest.FinishIsTheFinalBarrierWithoutWatermarks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishisthefinalbarrierwithoutwatermarks)<br>✅ [`SegmentWriterTest.EmptyVideoSegmentHasNoChannelFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-emptyvideosegmenthasnochannelfiles)<br>✅ [`SegmentWriterTest.AbortNeverPublishesOpenSegment`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-abortneverpublishesopensegment)<br>✅ [`SegmentWriterTest.TickListMismatchBlocksRename`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-ticklistmismatchblocksrename)<br>✅ [`SegmentWriterIncomplete.CountsPartDirectoriesOnly`](#t-sv-unit-segment-writer-and-sensors-segmentwriterincomplete-countspartdirectoriesonly)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/write`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-write)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/flush`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-flush)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/close`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-close)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/rename`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-rename)<br>✅ [`Session.RunsToTickLimitAndDrains`](#t-sv-unit-session-and-controller-session-runstoticklimitanddrains)<br>✅ [`Session.DelayedEncoderOutputIsFlushedOnDrain`](#t-sv-unit-session-and-controller-session-delayedencoderoutputisflushedondrain)<br>✅ [`Session.RequestStopDrainsAndFinalizes`](#t-sv-unit-session-and-controller-session-requeststopdrainsandfinalizes)<br>✅ [`Session.AbortAllNeverFinalizes`](#t-sv-unit-session-and-controller-session-abortallneverfinalizes)<br>✅ [`SpscRing.CapacityAndWraparound`](#t-sv-unit-spsc-and-batch-bench-spscring-capacityandwraparound)<br>✅ [`SpscRing.TransfersOnlyOnSuccess`](#t-sv-unit-spsc-and-batch-bench-spscring-transfersonlyonsuccess)<br>✅ [`SpscRing.ThreadedFifo`](#t-sv-unit-spsc-and-batch-bench-spscring-threadedfifo)<br>✅ [`SpscFanout.LogicalDepthAndAtomicAdmission`](#t-sv-unit-spsc-and-batch-bench-spscfanout-logicaldepthandatomicadmission)<br>✅ [`SpscFanout.AbortReleasesQueuedPayloads`](#t-sv-unit-spsc-and-batch-bench-spscfanout-abortreleasesqueuedpayloads)<br>✅ [`SpscFanout.ShutdownWakesConsumers`](#t-sv-unit-spsc-and-batch-bench-spscfanout-shutdownwakesconsumers)<br>✅ [`SpscFanout.ConcurrentShutdown`](#t-sv-unit-spsc-and-batch-bench-spscfanout-concurrentshutdown)<br>✅ [`FanoutBench.MutexAndSpsc`](#t-sv-unit-spsc-and-batch-bench-fanoutbench-mutexandspsc)<br>✅ [`Accounting.IdentityHoldsAcrossEveryVerdict`](#t-sv-unit-sync-and-assembler-accounting-identityholdsacrosseveryverdict)<br>✅ [`SegmentClock.HalfOpenIntervalBoundaries`](#t-sv-unit-time-and-clock-segmentclock-halfopenintervalboundaries)<br>✅ [`SegmentClock.NegativeRelativeTimesAreExcluded`](#t-sv-unit-time-and-clock-segmentclock-negativerelativetimesareexcluded)<br>✅ [`SegmentClock.VideoSegmentsUseScheduledTargetForNtsc`](#t-sv-unit-time-and-clock-segmentclock-videosegmentsusescheduledtargetforntsc)<br>✅ [`SegmentClock.SensorSegmentsAreRelativeToT0`](#t-sv-unit-time-and-clock-segmentclock-sensorsegmentsarerelativetot0)<br>✅ [`SegmentClock.VideoAndSensorShareOneBoundaryFunction`](#t-sv-unit-time-and-clock-segmentclock-videoandsensorshareoneboundaryfunction) | 72 / 72 | ✅ COVERED |
| **REQ-3.4** | **네트워크 통신 (HTTP)**<br>최소 20 s 간격 HTTP POST 상태 JSON 전송 (libcurl), 실패 격리 | ✅ [`StatusJson.FullSnapshotMatchesContractSchemaAndValues`](#t-sv-integration-net-statusjson-fullsnapshotmatchescontractschemaandvalues)<br>✅ [`StatusJson.DefaultSnapshotPrintsNullsForUnavailableValues`](#t-sv-integration-net-statusjson-defaultsnapshotprintsnullsforunavailablevalues)<br>✅ [`StatusJson.StatesAndSyncBasesAreLowercaseContractStrings`](#t-sv-integration-net-statusjson-statesandsyncbasesarelowercasecontractstrings)<br>✅ [`StatusJson.EscapesStringsIntoValidJson`](#t-sv-integration-net-statusjson-escapesstringsintovalidjson)<br>✅ [`NetworkIntegration.HttpPostToRefusedPortFailsWithoutThrowing`](#t-sv-integration-net-networkintegration-httpposttorefusedportfailswithoutthrowing)<br>✅ [`NetworkIntegration.StatusReporterCountsHttpFailuresWithoutPropagating`](#t-sv-integration-net-networkintegration-statusreportercountshttpfailureswithoutpropagating)<br>✅ [`NetworkIntegration.StatusBodyFromRealSessionReportsOnlyCommittedFiles`](#t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles)<br>✅ [`GMockStatusReporterInteraction.BootReportAbsoluteGridAndFloorSurviveFailures`](#t-sv-unit-gmock-interactions-gmockstatusreporterinteraction-bootreportabsolutegridandfloorsurvivefailures)<br>✅ [`StatusBoard.NextReportAssignsMonotoneSequence`](#t-sv-unit-session-and-controller-statusboard-nextreportassignsmonotonesequence)<br>✅ [`StatusBoard.SnapshotIsACopy`](#t-sv-unit-session-and-controller-statusboard-snapshotisacopy)<br>✅ [`StatusBoard.RecordSegmentRetainsLatestFifty`](#t-sv-unit-session-and-controller-statusboard-recordsegmentretainslatestfifty)<br>✅ [`StatusReporter.BootReportThenAbsoluteGrid`](#t-sv-unit-session-and-controller-statusreporter-bootreportthenabsolutegrid)<br>✅ [`StatusReporter.FailuresAreCountedAndScheduleStaysOnGrid`](#t-sv-unit-session-and-controller-statusreporter-failuresarecountedandschedulestaysongrid)<br>✅ [`StatusReporter.ThrowingClientDoesNotStopReporting`](#t-sv-unit-session-and-controller-statusreporter-throwingclientdoesnotstopreporting)<br>✅ [`StatusReporter.BootReportIsSentOnceAcrossSessions`](#t-sv-unit-session-and-controller-statusreporter-bootreportissentonceacrosssessions)<br>✅ [`StatusReporter.StopInterruptsWaitAndEndsReporting`](#t-sv-unit-session-and-controller-statusreporter-stopinterruptswaitandendsreporting)<br>✅ [`SessionStatusBatch.ValidatesModeAndInterval`](#t-sv-unit-session-status-batch-sessionstatusbatch-validatesmodeandinterval)<br>✅ [`SessionStatusBatch.PublishesOnDeadlineCommitStopAndDrain`](#t-sv-unit-session-status-batch-sessionstatusbatch-publishesondeadlinecommitstopanddrain)<br>✅ [`StatusBench.PerFrameAndBatched`](#t-sv-unit-spsc-and-batch-bench-statusbench-perframeandbatched) | 19 / 19 | ✅ COVERED |
| **REQ-3.5** | **IPC/RPC (MQTT)**<br>video/status 상태 발행, video/control start/stop 명령 수신 | ✅ [`StatusJson.StatesAndSyncBasesAreLowercaseContractStrings`](#t-sv-integration-net-statusjson-statesandsyncbasesarelowercasecontractstrings)<br>✅ [`ParseCommand.AcceptsStartAndStopWithOptionalTargetBootSeq`](#t-sv-integration-net-parsecommand-acceptsstartandstopwithoptionaltargetbootseq)<br>✅ [`ParseCommand.CollectorTargetIsOptionalAndStrict`](#t-sv-integration-net-parsecommand-collectortargetisoptionalandstrict)<br>✅ [`ParseCommand.RejectsMalformedPayloadsWithoutThrowing`](#t-sv-integration-net-parsecommand-rejectsmalformedpayloadswithoutthrowing)<br>⏭️ [`NetworkIntegration.RemoteControlCanBeDisabledWithoutLosingStatus`](#t-sv-integration-net-networkintegration-remotecontrolcanbedisabledwithoutlosingstatus)<br>✅ [`GMockControllerInteraction.RedeliveredStartIsDeduplicatedAndFactoryRunsOnce`](#t-sv-unit-gmock-interactions-gmockcontrollerinteraction-redeliveredstartisdeduplicatedandfactoryrunsonce)<br>✅ [`Controller.StartsIdle`](#t-sv-unit-session-and-controller-controller-startsidle)<br>✅ [`Controller.IdleStartRunningStopIdle`](#t-sv-unit-session-and-controller-controller-idlestartrunningstopidle)<br>✅ [`Controller.NormalEofReturnsToIdleWithoutError`](#t-sv-unit-session-and-controller-controller-normaleofreturnstoidlewithouterror)<br>✅ [`Controller.TickLimitReturnsToIdle`](#t-sv-unit-session-and-controller-controller-ticklimitreturnstoidle)<br>✅ [`Controller.RunningFailureThenRestartThenStop`](#t-sv-unit-session-and-controller-controller-runningfailurethenrestartthenstop)<br>✅ [`Controller.FailedStopGoesIdle`](#t-sv-unit-session-and-controller-controller-failedstopgoesidle)<br>✅ [`Controller.StopWhileStartingCancels`](#t-sv-unit-session-and-controller-controller-stopwhilestartingcancels)<br>✅ [`ControllerCommands.DuplicateStartAfterStopIsIgnored`](#t-sv-unit-session-and-controller-controllercommands-duplicatestartafterstopisignored)<br>✅ [`ControllerCommands.OnlyTargetCollectorStartsAndRequiresTargetForStop`](#t-sv-unit-session-and-controller-controllercommands-onlytargetcollectorstartsandrequirestargetforstop)<br>✅ [`ControllerCommands.DisabledRemoteControlAllowsLocalRecording`](#t-sv-unit-session-and-controller-controllercommands-disabledremotecontrolallowslocalrecording)<br>✅ [`ControllerCommands.TargetBootSequenceAbsentMatchingMismatching`](#t-sv-unit-session-and-controller-controllercommands-targetbootsequenceabsentmatchingmismatching)<br>✅ [`ControllerCommands.SubmitFromManyThreadsIsSafe`](#t-sv-unit-session-and-controller-controllercommands-submitfrommanythreadsissafe)<br>✅ [`ControllerRestart.HundredStartStopCyclesAreClean`](#t-sv-unit-session-and-controller-controllerrestart-hundredstartstopcyclesareclean)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-capturerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encodershutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storagerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/ConcurrentCaptureAndEncoder`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-concurrentcaptureandencoder) | 31 / 32 | ✅ COVERED |
| **REQ-3.6** | **OpenAPI 서버 연동**<br>POST /status · GET /status · POST /control → MQTT 전달, OpenAPI 스펙과 상태 본문 계약 | ✅ [`StatusJson.FullSnapshotMatchesContractSchemaAndValues`](#t-sv-integration-net-statusjson-fullsnapshotmatchescontractschemaandvalues)<br>✅ [`StatusJson.DefaultSnapshotPrintsNullsForUnavailableValues`](#t-sv-integration-net-statusjson-defaultsnapshotprintsnullsforunavailablevalues)<br>✅ [`StatusJson.StatesAndSyncBasesAreLowercaseContractStrings`](#t-sv-integration-net-statusjson-statesandsyncbasesarelowercasecontractstrings)<br>✅ [`StatusJson.EscapesStringsIntoValidJson`](#t-sv-integration-net-statusjson-escapesstringsintovalidjson)<br>✅ [`ParseCommand.AcceptsStartAndStopWithOptionalTargetBootSeq`](#t-sv-integration-net-parsecommand-acceptsstartandstopwithoptionaltargetbootseq)<br>✅ [`ParseCommand.RejectsMalformedPayloadsWithoutThrowing`](#t-sv-integration-net-parsecommand-rejectsmalformedpayloadswithoutthrowing)<br>✅ [`NetworkIntegration.StatusBodyFromRealSessionReportsOnlyCommittedFiles`](#t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles)<br>✅ [`BoundedQueue.ZeroCapacityIsRejected`](#t-sv-unit-bounded-queue-boundedqueue-zerocapacityisrejected)<br>✅ [`BoundedQueue.FifoOrderAndCapacityBoundary`](#t-sv-unit-bounded-queue-boundedqueue-fifoorderandcapacityboundary)<br>✅ [`BoundedQueue.MoveOnlyPayload`](#t-sv-unit-bounded-queue-boundedqueue-moveonlypayload)<br>✅ [`BoundedQueue.PopUntilReturnsImmediatelyForPastDeadline`](#t-sv-unit-bounded-queue-boundedqueue-popuntilreturnsimmediatelyforpastdeadline)<br>✅ [`BoundedQueue.CloseDrainsThenReportsEnd`](#t-sv-unit-bounded-queue-boundedqueue-closedrainsthenreportsend)<br>✅ [`BoundedQueue.AbortDiscardsQueuedItems`](#t-sv-unit-bounded-queue-boundedqueue-abortdiscardsqueueditems)<br>✅ [`BoundedQueue.ShutdownIsIdempotent`](#t-sv-unit-bounded-queue-boundedqueue-shutdownisidempotent)<br>✅ [`BoundedQueue.MultiProducerMultiConsumerPreservesEveryItem`](#t-sv-unit-bounded-queue-boundedqueue-multiproducermulticonsumerpreserveseveryitem)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedProducer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedProducer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-abort)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedConsumer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedConsumer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-abort)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesTimedConsumer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesTimedConsumer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-abort)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.BlockedProducerUnblockedByConsumerThenShutdown/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.BlockedProducerUnblockedByConsumerThenShutdown/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-abort)<br>✅ [`BufferPool.CapacityAndSlotSize`](#t-sv-unit-buffer-pool-bufferpool-capacityandslotsize)<br>✅ [`BufferPool.TryAcquireFailsImmediatelyWhenExhausted`](#t-sv-unit-buffer-pool-bufferpool-tryacquirefailsimmediatelywhenexhausted)<br>✅ [`BufferPool.MoveTransfersOwnershipWithoutReturning`](#t-sv-unit-buffer-pool-bufferpool-movetransfersownershipwithoutreturning)<br>✅ [`BufferPool.MoveAssignOverHeldLeaseReturnsTheOldSlot`](#t-sv-unit-buffer-pool-bufferpool-moveassignoverheldleasereturnstheoldslot)<br>✅ [`BufferPool.LeasesOutliveThePoolWithoutUseAfterFree`](#t-sv-unit-buffer-pool-bufferpool-leasesoutlivethepoolwithoutuseafterfree)<br>✅ [`BufferPool.AllSlotsReturnAndAreReusable`](#t-sv-unit-buffer-pool-bufferpool-allslotsreturnandarereusable)<br>✅ [`BufferPool.ConcurrentAcquireReleaseKeepsCount`](#t-sv-unit-buffer-pool-bufferpool-concurrentacquirereleasekeepscount)<br>✅ [`BufferPool.LeaseReleasedOnAnotherThreadAfterPoolDestroyed`](#t-sv-unit-buffer-pool-bufferpool-leasereleasedonanotherthreadafterpooldestroyed)<br>✅ [`CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-close)<br>✅ [`CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-abort)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth1)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth3)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth8)<br>✅ [`GMockStatusReporterInteraction.BootReportAbsoluteGridAndFloorSurviveFailures`](#t-sv-unit-gmock-interactions-gmockstatusreporterinteraction-bootreportabsolutegridandfloorsurvivefailures)<br>✅ [`VideoSourceContract/FakeVideoSource.RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-requeststopisidempotentandreadneverblocks)<br>✅ [`VideoSourceContract/FakeVideoSource.PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-poolexhaustionyieldsmissingwithoutblocking)<br>✅ [`VideoSourceContract/SyntheticVideoSource.RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-requeststopisidempotentandreadneverblocks)<br>✅ [`VideoSourceContract/SyntheticVideoSource.PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-poolexhaustionyieldsmissingwithoutblocking)<br>✅ [`SensorSourceContract/FakeSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-endofstreamisstickyorrepeatedreadsstaystable)<br>✅ [`SensorSourceContract/CsvSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-endofstreamisstickyorrepeatedreadsstaystable)<br>✅ [`SensorSourceContract/SimulatedSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-endofstreamisstickyorrepeatedreadsstaystable)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/write`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-write)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/flush`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-flush)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/close`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-close)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/rename`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-rename)<br>✅ [`StatusBoard.SnapshotIsACopy`](#t-sv-unit-session-and-controller-statusboard-snapshotisacopy)<br>✅ [`Session.AbortAllNeverFinalizes`](#t-sv-unit-session-and-controller-session-abortallneverfinalizes)<br>✅ [`Controller.RunningFailureThenRestartThenStop`](#t-sv-unit-session-and-controller-controller-runningfailurethenrestartthenstop)<br>✅ [`Controller.StopWhileStartingCancels`](#t-sv-unit-session-and-controller-controller-stopwhilestartingcancels)<br>✅ [`ControllerCommands.SubmitFromManyThreadsIsSafe`](#t-sv-unit-session-and-controller-controllercommands-submitfrommanythreadsissafe)<br>✅ [`ControllerRestart.HundredStartStopCyclesAreClean`](#t-sv-unit-session-and-controller-controllerrestart-hundredstartstopcyclesareclean)<br>✅ [`StatusReporter.FailuresAreCountedAndScheduleStaysOnGrid`](#t-sv-unit-session-and-controller-statusreporter-failuresarecountedandschedulestaysongrid)<br>✅ [`StatusReporter.ThrowingClientDoesNotStopReporting`](#t-sv-unit-session-and-controller-statusreporter-throwingclientdoesnotstopreporting)<br>✅ [`StatusReporter.StopInterruptsWaitAndEndsReporting`](#t-sv-unit-session-and-controller-statusreporter-stopinterruptswaitandendsreporting)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Capture`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-capture)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Encoder`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-encoder)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Sensor`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-sensor)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Storage`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-storage)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-capturerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encodershutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storagerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/ConcurrentCaptureAndEncoder`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-concurrentcaptureandencoder)<br>✅ [`SessionStatusBatch.PublishesOnDeadlineCommitStopAndDrain`](#t-sv-unit-session-status-batch-sessionstatusbatch-publishesondeadlinecommitstopanddrain)<br>✅ [`SpscFanout.ShutdownWakesConsumers`](#t-sv-unit-spsc-and-batch-bench-spscfanout-shutdownwakesconsumers)<br>✅ [`SpscFanout.ConcurrentShutdown`](#t-sv-unit-spsc-and-batch-bench-spscfanout-concurrentshutdown)<br>✅ [`StopStateContract.WaitReturnsFalseAfterStop`](#t-sv-unit-time-and-clock-stopstatecontract-waitreturnsfalseafterstop)<br>✅ [`StopStateContract.PastDeadlineReturnsTrue`](#t-sv-unit-time-and-clock-stopstatecontract-pastdeadlinereturnstrue) | 79 / 79 | ✅ COVERED |
| **REQ-3.7** | **테스트 &amp; 문서**<br>유닛 테스트(동기화 로직 포함), 전체 파이프라인·동기화 통합 테스트, 문서화 | ✅ [`BarcodeContract.ReferenceCodecMatchesPythonTool`](#t-sv-integration-core-barcodecontract-referencecodecmatchespythontool)<br>✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`CorePipelineE2E.BackToBackSessionsOnSharedBoardStartClean`](#t-sv-integration-core-corepipelinee2e-backtobacksessionsonsharedboardstartclean)<br>✅ [`GStreamerBackend.ThreeChannelSession`](#t-sv-integration-gstreamer-gstreamerbackend-threechannelsession)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`NetworkIntegration.StatusBodyFromRealSessionReportsOnlyCommittedFiles`](#t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles)<br>✅ [`FakeClock.ManualModeBlocksUntilAdvanced`](#t-sv-unit-time-and-clock-fakeclock-manualmodeblocksuntiladvanced)<br>✅ [`FakeClock.StopCancelsBlockedWait`](#t-sv-unit-time-and-clock-fakeclock-stopcancelsblockedwait)<br>✅ [`FakeClock.AutoAdvanceJumpsToDeadline`](#t-sv-unit-time-and-clock-fakeclock-autoadvancejumpstodeadline) | 11 / 11 | ✅ COVERED |

## 3. 7대 설계 불변식 추적표

설계안 §1의 불변식(`INV-1`~`INV-7`)마다 검증 케이스와 빌드 변형별 통과 수(Release / ASan+UBSan / TSan)를 보여줍니다. `—`는 해당 변형에서 그 케이스를 실행하지 않았음을 뜻합니다(TSan 프리셋은 sv_core 전용).

| ID | 불변식 | 검증 GTest 케이스 | Release | ASan+UBSan | TSan | 상태 |
|---|---|---|---:|---:|---:|---|
| **INV-1** | **전 채널 프레임 정합성**<br>확정 구간의 채널별 .h264 k번째 프레임은 항상 같은 set_id(= tick) | ✅ [`BarcodeContract.ReferenceCodecMatchesPythonTool`](#t-sv-integration-core-barcodecontract-referencecodecmatchespythontool)<br>✅ [`BarcodeContract.DrawBarcodeMatchesContractLayoutAndDecodes`](#t-sv-integration-core-barcodecontract-drawbarcodematchescontractlayoutanddecodes)<br>✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned)<br>✅ [`CudaNvenc.CudaSourceProducesGpuHwFrameWithoutCpuLease`](#t-sv-integration-cuda-nvenc-cudanvenc-cudasourceproducesgpuhwframewithoutcpulease)<br>✅ [`CudaNvenc.CudaNvencFourChannelSessionEndToEndPassesInspectRun`](#t-sv-integration-cuda-nvenc-cudanvenc-cudanvencfourchannelsessionendtoendpassesinspectrun)<br>✅ [`FfmpegAvailability.Linked`](#t-sv-integration-ffmpeg-ffmpegavailability-linked)<br>✅ [`FfmpegBackend.MjpegMetadataPoolPressureAndStop`](#t-sv-integration-ffmpeg-ffmpegbackend-mjpegmetadatapoolpressureandstop)<br>✅ [`FfmpegBackend.DelayedFramesAndSixEpochs`](#t-sv-integration-ffmpeg-ffmpegbackend-delayedframesandsixepochs)<br>✅ [`FfmpegBackend.InvalidInputs`](#t-sv-integration-ffmpeg-ffmpegbackend-invalidinputs)<br>✅ [`FfmpegBackend.ThreeChannel1080pSession`](#t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession)<br>✅ [`GStreamerBackend.ThreeChannelSession`](#t-sv-integration-gstreamer-gstreamerbackend-threechannelsession)<br>✅ [`MediaSessionE2E.PreserveCommitsDecodableSurvivorsAndStrictDropsAll`](#t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`EncodeFanout.AdmitsWholeSetAndKeepsPerChannelFifo`](#t-sv-unit-encode-fanout-encodefanout-admitswholesetandkeepsperchannelfifo)<br>✅ [`EncodeFanout.OneSaturatedChannelRejectsWholeSetWithoutTouchingOthers`](#t-sv-unit-encode-fanout-encodefanout-onesaturatedchannelrejectswholesetwithouttouchingothers)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth1)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth3)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth8)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth1)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth3)<br>✅ [`QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth8)<br>✅ [`VideoSourceContract/FakeVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-successfulreadyieldsfulli420framefortherequestedtick)<br>✅ [`VideoSourceContract/SyntheticVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-successfulreadyieldsfulli420framefortherequestedtick)<br>✅ [`EncodeFanout.PartialAdmissionIsAtomicAcrossSelectedChannels`](#t-sv-unit-recording-policy-encodefanout-partialadmissionisatomicacrossselectedchannels)<br>✅ [`SegmentWriterTest.WatermarksCommitSegmentAtomically`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-watermarkscommitsegmentatomically)<br>✅ [`SegmentWriterTest.StrictStillRequiresEveryTrackForAcceptedTicks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-strictstillrequireseverytrackforacceptedticks)<br>✅ [`SegmentWriterTest.PreserveCountsPartialSetsOnceAndIndexesOnlyAvailableTracks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preservecountspartialsetsonceandindexesonlyavailabletracks)<br>✅ [`SegmentWriterTest.PreserveRejectsEncodedMissingChannel`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsencodedmissingchannel)<br>✅ [`SegmentWriterTest.PreserveRejectsSwappedTicksWithEqualTrackCounts`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsswappedtickswithequaltrackcounts)<br>✅ [`SegmentWriterTest.TickListMismatchBlocksRename`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-ticklistmismatchblocksrename)<br>✅ [`Session.RunsToTickLimitAndDrains`](#t-sv-unit-session-and-controller-session-runstoticklimitanddrains)<br>✅ [`Session.DelayedEncoderOutputIsFlushedOnDrain`](#t-sv-unit-session-and-controller-session-delayedencoderoutputisflushedondrain)<br>✅ [`SessionStatusBatch.PublishesOnDeadlineCommitStopAndDrain`](#t-sv-unit-session-status-batch-sessionstatusbatch-publishesondeadlinecommitstopanddrain)<br>✅ [`SpscRing.ThreadedFifo`](#t-sv-unit-spsc-and-batch-bench-spscring-threadedfifo)<br>✅ [`SpscFanout.LogicalDepthAndAtomicAdmission`](#t-sv-unit-spsc-and-batch-bench-spscfanout-logicaldepthandatomicadmission)<br>✅ [`SpscFanout.ConcurrentShutdown`](#t-sv-unit-spsc-and-batch-bench-spscfanout-concurrentshutdown)<br>✅ [`FanoutBench.MutexAndSpsc`](#t-sv-unit-spsc-and-batch-bench-fanoutbench-mutexandspsc)<br>✅ [`FrameSetAssembler.AcceptedSetCarriesOneJobPerChannel`](#t-sv-unit-sync-and-assembler-framesetassembler-acceptedsetcarriesonejobperchannel) | ✅ 41/41 | ✅ 39/41 | ✅ 31/31 | ✅ COVERED |
| **INV-2** | **단독 디코딩 보장**<br>확정 구간의 .h264는 SPS/PPS + IDR로 시작하고 독립 디코딩 가능 | ✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`CudaNvenc.NvencH264ZeroCopySegmentSwitchForcesIdrAndStandaloneHeaders`](#t-sv-integration-cuda-nvenc-cudanvenc-nvench264zerocopysegmentswitchforcesidrandstandaloneheaders)<br>✅ [`CudaNvenc.NvencHevcZeroCopyProducesValidAnnexBIdr`](#t-sv-integration-cuda-nvenc-cudanvenc-nvenchevczerocopyproducesvalidannexbidr)<br>✅ [`CudaNvenc.NvencAcceptsCpuI420`](#t-sv-integration-cuda-nvenc-cudanvenc-nvencacceptscpui420)<br>✅ [`CudaNvenc.CudaNvencFourChannelSessionEndToEndPassesInspectRun`](#t-sv-integration-cuda-nvenc-cudanvenc-cudanvencfourchannelsessionendtoendpassesinspectrun)<br>✅ [`FfmpegBackend.ThreeChannel1080pSession`](#t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession)<br>✅ [`GStreamerBackend.ThreeChannelSession`](#t-sv-integration-gstreamer-gstreamerbackend-threechannelsession)<br>✅ [`X264Encoder.SegmentSwitchForcesIdrAndCopiesNals320x240`](#t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals320x240)<br>✅ [`X264Encoder.SegmentSwitchForcesIdrAndCopiesNals1920x1080`](#t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals1920x1080)<br>✅ [`MediaSessionE2E.PreserveCommitsDecodableSurvivorsAndStrictDropsAll`](#t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`SegmentWriterTest.EmptyVideoSegmentHasNoChannelFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-emptyvideosegmenthasnochannelfiles) | ✅ 14/14 | ✅ 10/14 | ✅ 4/4 | ✅ COVERED |
| **INV-3** | **손실·폐기 회계 보존**<br>expected = missing + timeout + offset + sync_passed, sync_passed = accepted + overload, dropped = Σ dropped.* | ✅ [`NullSink.DrivesSessionToCompletionWithoutCommits`](#t-sv-integration-bench-nullsink-drivessessiontocompletionwithoutcommits)<br>✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned)<br>✅ [`CorePipelineE2E.BackToBackSessionsOnSharedBoardStartClean`](#t-sv-integration-core-corepipelinee2e-backtobacksessionsonsharedboardstartclean)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`StatusJson.FullSnapshotMatchesContractSchemaAndValues`](#t-sv-integration-net-statusjson-fullsnapshotmatchescontractschemaandvalues)<br>✅ [`NetworkIntegration.StatusBodyFromRealSessionReportsOnlyCommittedFiles`](#t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles)<br>✅ [`EncodeFanout.OneSaturatedChannelRejectsWholeSetWithoutTouchingOthers`](#t-sv-unit-encode-fanout-encodefanout-onesaturatedchannelrejectswholesetwithouttouchingothers)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth1)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth3)<br>✅ [`QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth8)<br>✅ [`FrameSetAssembler.PreserveExcludesLateAndMissingChannelsAndChecksSurvivors`](#t-sv-unit-recording-policy-framesetassembler-preserveexcludeslateandmissingchannelsandcheckssurvivors)<br>✅ [`EncodeFanout.PartialAdmissionIsAtomicAcrossSelectedChannels`](#t-sv-unit-recording-policy-encodefanout-partialadmissionisatomicacrossselectedchannels)<br>✅ [`Session.RunsToTickLimitAndDrains`](#t-sv-unit-session-and-controller-session-runstoticklimitanddrains)<br>✅ [`SessionStatusBatch.ValidatesModeAndInterval`](#t-sv-unit-session-status-batch-sessionstatusbatch-validatesmodeandinterval)<br>✅ [`SpscRing.CapacityAndWraparound`](#t-sv-unit-spsc-and-batch-bench-spscring-capacityandwraparound)<br>✅ [`SpscRing.TransfersOnlyOnSuccess`](#t-sv-unit-spsc-and-batch-bench-spscring-transfersonlyonsuccess)<br>✅ [`SpscFanout.LogicalDepthAndAtomicAdmission`](#t-sv-unit-spsc-and-batch-bench-spscfanout-logicaldepthandatomicadmission)<br>✅ [`FrameSetAssembler.AbsentInputIsTimeout`](#t-sv-unit-sync-and-assembler-framesetassembler-absentinputistimeout)<br>✅ [`FrameSetAssembler.PublishPastDeadlineIsTimeout`](#t-sv-unit-sync-and-assembler-framesetassembler-publishpastdeadlineistimeout)<br>✅ [`FrameSetAssembler.ReasonPriorityTimeoutMissingOffset`](#t-sv-unit-sync-and-assembler-framesetassembler-reasonprioritytimeoutmissingoffset)<br>✅ [`FrameSetAssembler.NeverReportsOverloadItself`](#t-sv-unit-sync-and-assembler-framesetassembler-neverreportsoverloaditself)<br>✅ [`SyncMonitor.OverloadCountsAsSyncPass`](#t-sv-unit-sync-and-assembler-syncmonitor-overloadcountsassyncpass)<br>✅ [`SyncMonitor.MaxAndP99IncludeOffsetViolations`](#t-sv-unit-sync-and-assembler-syncmonitor-maxandp99includeoffsetviolations)<br>✅ [`SyncMonitor.BoundsOffsetStorageAndKeepsViolationsAfterPromotion`](#t-sv-unit-sync-and-assembler-syncmonitor-boundsoffsetstorageandkeepsviolationsafterpromotion)<br>✅ [`SyncMonitor.HistogramUsesNearestRankAcrossCoarseAndOverflowBuckets`](#t-sv-unit-sync-and-assembler-syncmonitor-histogramusesnearestrankacrosscoarseandoverflowbuckets)<br>✅ [`SyncMonitor.EmptyMonitorIsUnlockedAndConsistent`](#t-sv-unit-sync-and-assembler-syncmonitor-emptymonitorisunlockedandconsistent)<br>✅ [`Accounting.IdentityHoldsAcrossEveryVerdict`](#t-sv-unit-sync-and-assembler-accounting-identityholdsacrosseveryverdict) | ✅ 30/30 | ✅ 30/30 | ✅ 26/26 | ✅ COVERED |
| **INV-4** | **정직한 2 ms 동기화**<br>accepted 세트는 offset ≤ 2,000,000 ns, 폐기 전 max/p99 오차와 통과율을 숨기지 않음 | ✅ [`CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr)<br>✅ [`LatestFrameGrabberIntegration.TraitsReportHostObservationWithoutExposureVerification`](#t-sv-integration-media-latestframegrabberintegration-traitsreporthostobservationwithoutexposureverification)<br>✅ [`LatestFrameGrabberIntegration.ExpiresFramesOlderThanTwoPeriods`](#t-sv-integration-media-latestframegrabberintegration-expiresframesolderthantwoperiods)<br>✅ [`StatusJson.FullSnapshotMatchesContractSchemaAndValues`](#t-sv-integration-net-statusjson-fullsnapshotmatchescontractschemaandvalues)<br>✅ [`StatusJson.StatesAndSyncBasesAreLowercaseContractStrings`](#t-sv-integration-net-statusjson-statesandsyncbasesarelowercasecontractstrings)<br>✅ [`RecordingPolicy.SessionUsesHardwareClockAndOnlyAllocatesNeededPools`](#t-sv-unit-recording-policy-recordingpolicy-sessionuseshardwareclockandonlyallocatesneededpools)<br>✅ [`FrameSetAssembler.HardwareUsesCommonTimestampsOrFallsBackForWholeSet`](#t-sv-unit-recording-policy-framesetassembler-hardwareusescommontimestampsorfallsbackforwholeset)<br>✅ [`FrameSetAssembler.PreserveExcludesLateAndMissingChannelsAndChecksSurvivors`](#t-sv-unit-recording-policy-framesetassembler-preserveexcludeslateandmissingchannelsandcheckssurvivors)<br>✅ [`FrameSetAssembler.OffsetBoundaryAtPlusMinusOneNanosecond`](#t-sv-unit-sync-and-assembler-framesetassembler-offsetboundaryatplusminusonenanosecond)<br>✅ [`FrameSetAssembler.CustomMaxOffset`](#t-sv-unit-sync-and-assembler-framesetassembler-custommaxoffset)<br>✅ [`CommonTraits.PromotesOnlyWhenAllChannelsShareDomainAndEvent`](#t-sv-unit-sync-and-assembler-commontraits-promotesonlywhenallchannelssharedomainandevent)<br>✅ [`CommonTraits.PartialHardwareChannelsAreNotPromoted`](#t-sv-unit-sync-and-assembler-commontraits-partialhardwarechannelsarenotpromoted)<br>✅ [`CommonTraits.DomainOrEventMismatchBlocksPromotion`](#t-sv-unit-sync-and-assembler-commontraits-domainoreventmismatchblockspromotion)<br>✅ [`CommonTraits.SourceClockPromotionFollowsTheSameRule`](#t-sv-unit-sync-and-assembler-commontraits-sourceclockpromotionfollowsthesamerule)<br>✅ [`SyncMonitor.MaxAndP99IncludeOffsetViolations`](#t-sv-unit-sync-and-assembler-syncmonitor-maxandp99includeoffsetviolations)<br>✅ [`SyncMonitor.BoundsOffsetStorageAndKeepsViolationsAfterPromotion`](#t-sv-unit-sync-and-assembler-syncmonitor-boundsoffsetstorageandkeepsviolationsafterpromotion)<br>✅ [`SyncMonitor.HistogramUsesNearestRankAcrossCoarseAndOverflowBuckets`](#t-sv-unit-sync-and-assembler-syncmonitor-histogramusesnearestrankacrosscoarseandoverflowbuckets) | ✅ 17/17 | ✅ 17/17 | ✅ 13/13 | ✅ COVERED |
| **INV-5** | **완결 구간만 공개**<br>모든 생산자 완료 표지·tick 대조·I/O 성공 후 rename된 구간만 saved_files에 노출 | ✅ [`NullSink.DrivesSessionToCompletionWithoutCommits`](#t-sv-integration-bench-nullsink-drivessessiontocompletionwithoutcommits)<br>✅ [`CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr)<br>✅ [`CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned)<br>✅ [`MediaSessionE2E.PreserveCommitsDecodableSurvivorsAndStrictDropsAll`](#t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall)<br>✅ [`MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments)<br>✅ [`NetworkIntegration.StatusBodyFromRealSessionReportsOnlyCommittedFiles`](#t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles)<br>✅ [`GMockSessionInteraction.CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish`](#t-sv-unit-gmock-interactions-gmocksessioninteraction-cleanshutdownordersencodeflushendofstreamthenfinish)<br>✅ [`Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/EncoderThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-encoderthrows)<br>✅ [`Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/SourceThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-sourcethrows)<br>✅ [`SegmentWriterTest.WatermarksCommitSegmentAtomically`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-watermarkscommitsegmentatomically)<br>✅ [`SegmentWriterTest.CommitCallbackSeesFinalManifestAndClosedFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-commitcallbackseesfinalmanifestandclosedfiles)<br>✅ [`SegmentWriterTest.UnreadablePartDirectoryBlocksSyncAndPublication`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-unreadablepartdirectoryblockssyncandpublication)<br>✅ [`SegmentWriterTest.StrictStillRequiresEveryTrackForAcceptedTicks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-strictstillrequireseverytrackforacceptedticks)<br>✅ [`SegmentWriterTest.PreserveCountsPartialSetsOnceAndIndexesOnlyAvailableTracks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preservecountspartialsetsonceandindexesonlyavailabletracks)<br>✅ [`SegmentWriterTest.PreserveRejectsEncodedMissingChannel`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsencodedmissingchannel)<br>✅ [`SegmentWriterTest.PreserveRejectsSwappedTicksWithEqualTrackCounts`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsswappedtickswithequaltrackcounts)<br>✅ [`SegmentWriterTest.FinishCommitsShortLastSegment`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishcommitsshortlastsegment)<br>✅ [`SegmentWriterTest.FinishIsTheFinalBarrierWithoutWatermarks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishisthefinalbarrierwithoutwatermarks)<br>✅ [`SegmentWriterTest.EmptyVideoSegmentHasNoChannelFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-emptyvideosegmenthasnochannelfiles)<br>✅ [`SegmentWriterTest.AbortNeverPublishesOpenSegment`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-abortneverpublishesopensegment)<br>✅ [`SegmentWriterTest.TickListMismatchBlocksRename`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-ticklistmismatchblocksrename)<br>✅ [`SegmentWriterIncomplete.CountsPartDirectoriesOnly`](#t-sv-unit-segment-writer-and-sensors-segmentwriterincomplete-countspartdirectoriesonly)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/write`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-write)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/flush`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-flush)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/close`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-close)<br>✅ [`Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/rename`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-rename)<br>✅ [`StatusBoard.RecordSegmentRetainsLatestFifty`](#t-sv-unit-session-and-controller-statusboard-recordsegmentretainslatestfifty)<br>✅ [`Session.RequestStopDrainsAndFinalizes`](#t-sv-unit-session-and-controller-session-requeststopdrainsandfinalizes)<br>✅ [`Session.AbortAllNeverFinalizes`](#t-sv-unit-session-and-controller-session-abortallneverfinalizes)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Capture`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-capture)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Encoder`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-encoder)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Sensor`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-sensor)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Storage`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-storage)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-capturerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encodershutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storagerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/ConcurrentCaptureAndEncoder`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-concurrentcaptureandencoder) | ✅ 47/47 | ✅ 47/47 | ✅ 43/43 | ✅ COVERED |
| **INV-6** | **무교착 종료**<br>큐가 close/abort되면 생산자·소비자 어느 스레드도 무한 대기하지 않음 | ✅ [`NullSink.AbortIsSafeAtAnyPoint`](#t-sv-integration-bench-nullsink-abortissafeatanypoint)<br>✅ [`CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned)<br>✅ [`GStreamerFile.RewindPreservesPixels`](#t-sv-integration-gstreamer-gstreamerfile-rewindpreservespixels)<br>✅ [`LatestFrameGrabberIntegration.StopReleasesBlockedReaderAndGrabberPromptly`](#t-sv-integration-media-latestframegrabberintegration-stopreleasesblockedreaderandgrabberpromptly)<br>✅ [`FileSourceIntegration.LoopRewindPreservesFrameZeroPixelsAcrossEpochs`](#t-sv-integration-media-filesourceintegration-looprewindpreservesframezeropixelsacrossepochs)<br>✅ [`NetworkIntegration.HttpPostToRefusedPortFailsWithoutThrowing`](#t-sv-integration-net-networkintegration-httpposttorefusedportfailswithoutthrowing)<br>✅ [`NetworkIntegration.StatusReporterCountsHttpFailuresWithoutPropagating`](#t-sv-integration-net-networkintegration-statusreportercountshttpfailureswithoutpropagating)<br>✅ [`BoundedQueue.PopUntilReturnsImmediatelyForPastDeadline`](#t-sv-unit-bounded-queue-boundedqueue-popuntilreturnsimmediatelyforpastdeadline)<br>✅ [`BoundedQueue.CloseDrainsThenReportsEnd`](#t-sv-unit-bounded-queue-boundedqueue-closedrainsthenreportsend)<br>✅ [`BoundedQueue.AbortDiscardsQueuedItems`](#t-sv-unit-bounded-queue-boundedqueue-abortdiscardsqueueditems)<br>✅ [`BoundedQueue.ShutdownIsIdempotent`](#t-sv-unit-bounded-queue-boundedqueue-shutdownisidempotent)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedProducer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedProducer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-abort)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedConsumer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedConsumer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-abort)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesTimedConsumer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.WakesTimedConsumer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-abort)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.BlockedProducerUnblockedByConsumerThenShutdown/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-close)<br>✅ [`CloseAndAbort/BoundedQueueShutdown.BlockedProducerUnblockedByConsumerThenShutdown/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-abort)<br>✅ [`BufferPool.TryAcquireFailsImmediatelyWhenExhausted`](#t-sv-unit-buffer-pool-bufferpool-tryacquirefailsimmediatelywhenexhausted)<br>✅ [`EncodeFanout.CloseDrainsThenEnds`](#t-sv-unit-encode-fanout-encodefanout-closedrainsthenends)<br>✅ [`EncodeFanout.AbortDiscardsQueuedJobs`](#t-sv-unit-encode-fanout-encodefanout-abortdiscardsqueuedjobs)<br>✅ [`CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-close)<br>✅ [`CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-abort)<br>✅ [`CloseAndAbort/FanoutShutdown.ShutdownIsIdempotent/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-close)<br>✅ [`CloseAndAbort/FanoutShutdown.ShutdownIsIdempotent/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-abort)<br>✅ [`GMockSessionInteraction.CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish`](#t-sv-unit-gmock-interactions-gmocksessioninteraction-cleanshutdownordersencodeflushendofstreamthenfinish)<br>✅ [`VideoSourceContract/FakeVideoSource.RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-requeststopisidempotentandreadneverblocks)<br>✅ [`VideoSourceContract/FakeVideoSource.PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-poolexhaustionyieldsmissingwithoutblocking)<br>✅ [`VideoSourceContract/SyntheticVideoSource.RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-requeststopisidempotentandreadneverblocks)<br>✅ [`VideoSourceContract/SyntheticVideoSource.PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-poolexhaustionyieldsmissingwithoutblocking)<br>✅ [`Session.RunsToTickLimitAndDrains`](#t-sv-unit-session-and-controller-session-runstoticklimitanddrains)<br>✅ [`Session.RequestStopDrainsAndFinalizes`](#t-sv-unit-session-and-controller-session-requeststopdrainsandfinalizes)<br>✅ [`Session.AbortAllNeverFinalizes`](#t-sv-unit-session-and-controller-session-abortallneverfinalizes)<br>✅ [`Controller.StopWhileStartingCancels`](#t-sv-unit-session-and-controller-controller-stopwhilestartingcancels)<br>✅ [`StatusReporter.StopInterruptsWaitAndEndsReporting`](#t-sv-unit-session-and-controller-statusreporter-stopinterruptswaitandendsreporting)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Capture`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-capture)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Encoder`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-encoder)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Sensor`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-sensor)<br>✅ [`Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Storage`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-storage)<br>✅ [`SessionStatusBatch.PublishesOnDeadlineCommitStopAndDrain`](#t-sv-unit-session-status-batch-sessionstatusbatch-publishesondeadlinecommitstopanddrain)<br>✅ [`SpscFanout.LogicalDepthAndAtomicAdmission`](#t-sv-unit-spsc-and-batch-bench-spscfanout-logicaldepthandatomicadmission)<br>✅ [`SpscFanout.AbortReleasesQueuedPayloads`](#t-sv-unit-spsc-and-batch-bench-spscfanout-abortreleasesqueuedpayloads)<br>✅ [`SpscFanout.ShutdownWakesConsumers`](#t-sv-unit-spsc-and-batch-bench-spscfanout-shutdownwakesconsumers)<br>✅ [`SpscFanout.ConcurrentShutdown`](#t-sv-unit-spsc-and-batch-bench-spscfanout-concurrentshutdown)<br>✅ [`FakeClock.StopCancelsBlockedWait`](#t-sv-unit-time-and-clock-fakeclock-stopcancelsblockedwait)<br>✅ [`StopStateContract.WaitReturnsFalseAfterStop`](#t-sv-unit-time-and-clock-stopstatecontract-waitreturnsfalseafterstop) | ✅ 47/47 | ✅ 47/47 | ✅ 41/41 | ✅ COVERED |
| **INV-7** | **무오염 재시작**<br>start/stop 반복 후에도 이전 세션의 promise·큐·버퍼 풀·통계가 남지 않음 | ✅ [`CorePipelineE2E.BackToBackSessionsOnSharedBoardStartClean`](#t-sv-integration-core-corepipelinee2e-backtobacksessionsonsharedboardstartclean)<br>✅ [`BufferPool.LeasesOutliveThePoolWithoutUseAfterFree`](#t-sv-unit-buffer-pool-bufferpool-leasesoutlivethepoolwithoutuseafterfree)<br>✅ [`BufferPool.AllSlotsReturnAndAreReusable`](#t-sv-unit-buffer-pool-bufferpool-allslotsreturnandarereusable)<br>✅ [`BufferPool.LeaseReleasedOnAnotherThreadAfterPoolDestroyed`](#t-sv-unit-buffer-pool-bufferpool-leasereleasedonanotherthreadafterpooldestroyed)<br>✅ [`EncodeFanout.AbortDiscardsQueuedJobs`](#t-sv-unit-encode-fanout-encodefanout-abortdiscardsqueuedjobs)<br>✅ [`GMockControllerInteraction.RedeliveredStartIsDeduplicatedAndFactoryRunsOnce`](#t-sv-unit-gmock-interactions-gmockcontrollerinteraction-redeliveredstartisdeduplicatedandfactoryrunsonce)<br>✅ [`RecordingPolicy.CudaRequiresDirectDecodeAndNvenc`](#t-sv-unit-recording-policy-recordingpolicy-cudarequiresdirectdecodeandnvenc)<br>✅ [`RecordingPolicy.SessionUsesHardwareClockAndOnlyAllocatesNeededPools`](#t-sv-unit-recording-policy-recordingpolicy-sessionuseshardwareclockandonlyallocatesneededpools)<br>✅ [`Controller.IdleStartRunningStopIdle`](#t-sv-unit-session-and-controller-controller-idlestartrunningstopidle)<br>✅ [`Controller.RunningFailureThenRestartThenStop`](#t-sv-unit-session-and-controller-controller-runningfailurethenrestartthenstop)<br>✅ [`Controller.StopWhileStartingCancels`](#t-sv-unit-session-and-controller-controller-stopwhilestartingcancels)<br>✅ [`ControllerCommands.DuplicateStartAfterStopIsIgnored`](#t-sv-unit-session-and-controller-controllercommands-duplicatestartafterstopisignored)<br>✅ [`ControllerRestart.HundredStartStopCyclesAreClean`](#t-sv-unit-session-and-controller-controllerrestart-hundredstartstopcyclesareclean)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-capturerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encodershutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorrun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageinit)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storagerun)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageshutdown)<br>✅ [`Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/ConcurrentCaptureAndEncoder`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-concurrentcaptureandencoder)<br>✅ [`SpscFanout.AbortReleasesQueuedPayloads`](#t-sv-unit-spsc-and-batch-bench-spscfanout-abortreleasesqueuedpayloads)<br>✅ [`FrameSetAssembler.DroppedSetReturnsEveryLease`](#t-sv-unit-sync-and-assembler-framesetassembler-droppedsetreturnseverylease) | ✅ 28/28 | ✅ 28/28 | ✅ 28/28 | ✅ COVERED |

## 4. 테스트 아키텍처

```mermaid
flowchart TB
    subgraph UNIT["Unit 계층 — LSP Typed · GMock · Core (sv_unit_*)"]
        direction LR
        B_sv_unit_bounded_queue["sv_unit_bounded_queue<br/>16 cases · 16 pass"]
        B_sv_unit_buffer_pool["sv_unit_buffer_pool<br/>8 cases · 8 pass"]
        B_sv_unit_encode_fanout["sv_unit_encode_fanout<br/>14 cases · 14 pass"]
        B_sv_unit_frame_payload_and_pool_bench["sv_unit_frame_payload_and_pool_bench<br/>6 cases · 6 pass"]
        B_sv_unit_gmock_interactions["sv_unit_gmock_interactions<br/>5 cases · 5 pass"]
        B_sv_unit_lsp_contracts["sv_unit_lsp_contracts<br/>14 cases · 14 pass"]
        B_sv_unit_recording_policy["sv_unit_recording_policy<br/>5 cases · 5 pass"]
        B_sv_unit_segment_writer_and_sensors["sv_unit_segment_writer_and_sensors<br/>22 cases · 22 pass"]
        B_sv_unit_session_and_controller["sv_unit_session_and_controller<br/>42 cases · 42 pass"]
        B_sv_unit_session_status_batch["sv_unit_session_status_batch<br/>2 cases · 2 pass"]
        B_sv_unit_spsc_and_batch_bench["sv_unit_spsc_and_batch_bench<br/>9 cases · 9 pass"]
        B_sv_unit_sync_and_assembler["sv_unit_sync_and_assembler<br/>27 cases · 27 pass"]
        B_sv_unit_time_and_clock["sv_unit_time_and_clock<br/>15 cases · 15 pass"]
    end
    subgraph INTEG["Integration 계층 — Core E2E · Media · Bench · Net (sv_integration_*)"]
        direction LR
        B_sv_integration_bench["sv_integration_bench<br/>6 cases · 6 pass"]
        B_sv_integration_core["sv_integration_core<br/>10 cases · 10 pass"]
        B_sv_integration_cuda_nvenc["sv_integration_cuda_nvenc<br/>5 cases · 5 pass"]
        B_sv_integration_ffmpeg["sv_integration_ffmpeg<br/>5 cases · 5 pass"]
        B_sv_integration_gstreamer["sv_integration_gstreamer<br/>8 cases · 8 pass"]
        B_sv_integration_media["sv_integration_media<br/>13 cases · 13 pass"]
        B_sv_integration_net["sv_integration_net<br/>11 cases · 10 pass"]
    end
    subgraph SMOKE["Smoke / E2E 계층"]
        direction LR
        S1["ctest -L smoke"]
        S2["tools/smoke_test.sh · tests/e2e (Compose)"]
    end
    subgraph DOCS["Living Documentation 파이프라인"]
        direction LR
        D1["RecordProperty spec_* · metric_*"]
        D2["--gtest_output=json (Release · ASan+UBSan · TSan)"]
        D3["tools/gen_gtest_docs.py"]
        D4["docs/TEST_SPECIFICATION.md"]
        D5["docs/reports/gtest/gtest_summary.json"]
        D1 --> D2 --> D3
        D3 --> D4
        D3 --> D5
    end
    UNIT --> INTEG --> SMOKE --> DOCS
    TDD["tools/tdd_loop.sh — Red → Green → Refactor"] -.-> UNIT
    TDD -.-> D3
    classDef pass fill:#dcfce7,stroke:#15803d,color:#14532d
    classDef fail fill:#fee2e2,stroke:#b91c1c,color:#7f1d1d
    classDef idle fill:#f3f4f6,stroke:#9ca3af,color:#374151
    class B_sv_unit_bounded_queue,B_sv_unit_buffer_pool,B_sv_unit_encode_fanout,B_sv_unit_frame_payload_and_pool_bench,B_sv_unit_gmock_interactions,B_sv_unit_lsp_contracts,B_sv_unit_recording_policy,B_sv_unit_segment_writer_and_sensors,B_sv_unit_session_and_controller,B_sv_unit_session_status_batch,B_sv_unit_spsc_and_batch_bench,B_sv_unit_sync_and_assembler,B_sv_unit_time_and_clock,B_sv_integration_bench,B_sv_integration_core,B_sv_integration_cuda_nvenc,B_sv_integration_ffmpeg,B_sv_integration_gstreamer,B_sv_integration_media,B_sv_integration_net pass
```

## 5. 실행 가능한 BDD 명세서

각 케이스의 Given / When / Then은 테스트 코드의 `SV_SPEC(...)`에서, 상태·소요 시간·지표는 이번 실행에서 자동으로 채워집니다.

### `sv_integration_bench`

#### 스위트 `NullSink` — 3/3 PASS · 2,216 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ConsumesLargeMixedEventStreamWithoutThrowing`](#t-sv-integration-bench-nullsink-consumeslargemixedeventstreamwithoutthrowing) | NullSink는 대량 혼합 이벤트를 막힘 없이 소비 | 0 | REQ-3.3 | — | ✅ PASS | — |
| ✅ PASS | [`AbortIsSafeAtAnyPoint`](#t-sv-integration-bench-nullsink-abortissafeatanypoint) | NullSink abort는 어느 시점에서도 안전 | 0 | REQ-3.3 | INV-6 | ✅ PASS | — |
| ✅ PASS | [`DrivesSessionToCompletionWithoutCommits`](#t-sv-integration-bench-nullsink-drivessessiontocompletionwithoutcommits) | NullSink 저장으로 세션이 커밋 없이 끝까지 실행 | 2,216 | REQ-3.2, REQ-3.3 | INV-3, INV-5 | ✅ PASS | — |

<a id="t-sv-integration-bench-nullsink-consumeslargemixedeventstreamwithoutthrowing"></a>

##### ✅ `NullSink.ConsumesLargeMixedEventStreamWithoutThrowing` — NullSink는 대량 혼합 이벤트를 막힘 없이 소비

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (63 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | — |
| **Given** | 4채널 5,000세트 분량의 SetRecord·AccessUnit·SensorSample·SegmentDone 이벤트 |
| **When** | 모든 이벤트를 write()하고 finish() 호출 |
| **Then** | 예외 없이 30 s 안에 끝남 |
| 측정 지표 | `events_ms` = **0.722214** |
| 바이너리 | `sv_integration_bench` |

<a id="t-sv-integration-bench-nullsink-abortissafeatanypoint"></a>

##### ✅ `NullSink.AbortIsSafeAtAnyPoint` — NullSink abort는 어느 시점에서도 안전

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-6 |
| **Given** | 이벤트를 하나 받은 sink와 아무것도 받지 않은 sink |
| **When** | abort()를 반복 호출 |
| **Then** | 예외·대기 없이 반환되고 중복 abort도 안전 |
| 바이너리 | `sv_integration_bench` |

<a id="t-sv-integration-bench-nullsink-drivessessiontocompletionwithoutcommits"></a>

##### ✅ `NullSink.DrivesSessionToCompletionWithoutCommits` — NullSink 저장으로 세션이 커밋 없이 끝까지 실행

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (2,216 ms) · ASan+UBSan ✅ PASS (2,226 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-3, INV-5 |
| **Given** | 합성 3채널, codec=null, max_sets=50, sink_factory가 make_null_sink를 반환 |
| **When** | 세션을 tick 한도까지 실행 |
| **Then** | 커밋된 구간과 saved_files가 없고 회계식이 성립하며 프레임은 인코더를 통과 |
| 측정 지표 | `expected_sets` = **50** · `accepted_sets` = **50** |
| 바이너리 | `sv_integration_bench` |

#### 스위트 `PreloadedSource` — 1/1 PASS · 13 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`LoopsPreloadedFramesWithOriginalBarcodesAndNewEpochs`](#t-sv-integration-bench-preloadedsource-loopspreloadedframeswithoriginalbarcodesandnewepochs) | 사전 적재 소스는 원본 바코드·픽셀로 반복하고 epoch를 증가 | 13 | REQ-3.1 | — | ✅ PASS | — |

<a id="t-sv-integration-bench-preloadedsource-loopspreloadedframeswithoriginalbarcodesandnewepochs"></a>

##### ✅ `PreloadedSource.LoopsPreloadedFramesWithOriginalBarcodesAndNewEpochs` — 사전 적재 소스는 원본 바코드·픽셀로 반복하고 epoch를 증가

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (13 ms) · ASan+UBSan ✅ PASS (24 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 8프레임 AVI를 loop=true, preloaded=true로 적재한 소스와 4슬롯 풀 |
| **When** | 27 tick을 순서대로 읽음 |
| **Then** | 매 tick 프레임이 나오고 epoch=tick/8, seq=tick%8이며 반복 프레임의 픽셀 해시와 원본 바코드가 같음 |
| 바이너리 | `sv_integration_bench` |

#### 스위트 `RawEncoder` — 2/2 PASS · 43 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`OutputIsExactI420Frames320x240`](#t-sv-integration-bench-rawencoder-outputisexacti420frames320x240) | Raw 인코더는 입력 I420 프레임을 그대로 출력 (320x240) | 4.0 | REQ-3.3 | — | ✅ PASS | — |
| ✅ PASS | [`OutputIsExactI420Frames1920x1080`](#t-sv-integration-bench-rawencoder-outputisexacti420frames1920x1080) | Raw 인코더는 입력 I420 프레임을 그대로 출력 (1920x1080) | 39 | REQ-3.3 | — | ✅ PASS | — |

<a id="t-sv-integration-bench-rawencoder-outputisexacti420frames320x240"></a>

##### ✅ `RawEncoder.OutputIsExactI420Frames320x240` — Raw 인코더는 입력 I420 프레임을 그대로 출력 (320x240)

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (10 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | — |
| **Given** | 바코드가 그려진 320x240 I420 프레임 12개와 make_raw_encoder |
| **When** | 프레임마다 encode() 후 flush() |
| **Then** | AU마다 정확히 W*H*3/2 바이트이고 바코드가 원본과 같으며 총 바이트가 프레임 수와 일치 |
| 측정 지표 | `raw_bytes` = **1382400** |
| 바이너리 | `sv_integration_bench` |

<a id="t-sv-integration-bench-rawencoder-outputisexacti420frames1920x1080"></a>

##### ✅ `RawEncoder.OutputIsExactI420Frames1920x1080` — Raw 인코더는 입력 I420 프레임을 그대로 출력 (1920x1080)

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (39 ms) · ASan+UBSan ✅ PASS (71 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | — |
| **Given** | 바코드가 그려진 2 MP I420 프레임 3개와 make_raw_encoder |
| **When** | 프레임마다 encode() 후 flush() |
| **Then** | AU마다 정확히 3,110,400 바이트이고 바코드가 원본과 같음 |
| 측정 지표 | `raw_bytes` = **9331200** |
| 바이너리 | `sv_integration_bench` |

### `sv_integration_core`

#### 스위트 `BarcodeContract` — 2/2 PASS · 3.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ReferenceCodecMatchesPythonTool`](#t-sv-integration-core-barcodecontract-referencecodecmatchespythontool) | 픽셀 바코드 CRC-8 참조 벡터가 Python 검증기와 일치 | 0 | REQ-3.2, REQ-3.7 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`DrawBarcodeMatchesContractLayoutAndDecodes`](#t-sv-integration-core-barcodecontract-drawbarcodematchescontractlayoutanddecodes) | draw_barcode가 계약 레이아웃을 따르고 손상을 검출 | 3.0 | REQ-3.2 | INV-1 | ✅ PASS | ✅ PASS |

<a id="t-sv-integration-core-barcodecontract-referencecodecmatchespythontool"></a>

##### ✅ `BarcodeContract.ReferenceCodecMatchesPythonTool` — 픽셀 바코드 CRC-8 참조 벡터가 Python 검증기와 일치

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2, REQ-3.7 |
| 불변식 | INV-1 |
| **Given** | CRC-8/SMBUS 검사 문자열 "123456789"와 tools/barcode_codec.py가 만든 바코드 벡터 |
| **When** | C++ 참조 코덱으로 CRC와 8바이트 바코드 페이로드를 계산 |
| **Then** | CRC=0xF4이고 두 벡터가 Python 도구 출력과 바이트 단위로 같아 오프라인 프레임 정합 검증의 기준이 일치 |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-barcodecontract-drawbarcodematchescontractlayoutanddecodes"></a>

##### ✅ `BarcodeContract.DrawBarcodeMatchesContractLayoutAndDecodes` — draw_barcode가 계약 레이아웃을 따르고 손상을 검출

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (3.0 ms) · ASan+UBSan ✅ PASS (8.0 ms) · Clang TSan ✅ PASS (23 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-1 |
| **Given** | 320x240~1920x1080 I420 프레임 5종과 채널·seq·epoch 페이로드 |
| **When** | sv::draw_barcode로 그린 뒤 디코딩하고 페이로드 셀 1개 또는 프리앰블 셀을 반전 |
| **Then** | 셀 크기 16/32·Y=16/235·MSB 우선 배치가 정확히 일치하고 디코딩 결과가 같으며 손상은 CrcError/BadPreamble로 구분 |
| 바이너리 | `sv_integration_core` |

#### 스위트 `CorePipelineE2E` — 5/5 PASS · 26,468 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ThreeChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr) | 3채널 3구간 세션: 경계 결손 세트 폐기 후 다음 실제 세트가 IDR | 6,244 | REQ-3.2, REQ-3.3, REQ-3.7 | INV-1, INV-2, INV-3, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FourChannelsThreeSegmentsBoundaryDropForcesIdr`](#t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr) | 4채널 3구간 세션: 경계 결손 세트 폐기 후 다음 실제 세트가 IDR | 6,245 | REQ-3.2, REQ-3.3, REQ-3.7 | INV-1, INV-2, INV-3, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr`](#t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr) | 2 ms 초과 오프셋 구간은 영상 없이 커밋되고 다음 구간은 IDR로 재시작 | 6,244 | REQ-3.2, REQ-3.3, REQ-3.7 | INV-1, INV-2, INV-3, INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned`](#t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned) | 저장 단계 정체는 조립기의 세트 단위 overload 폐기로만 나타남 | 4,243 | REQ-3.2, REQ-3.3 | INV-1, INV-3, INV-5, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BackToBackSessionsOnSharedBoardStartClean`](#t-sv-integration-core-corepipelinee2e-backtobacksessionsonsharedboardstartclean) | 같은 StatusBoard에서 연속 세션이 이전 세션 상태 없이 시작 | 3,492 | REQ-3.2, REQ-3.7 | INV-3, INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-integration-core-corepipelinee2e-threechannelsthreesegmentsboundarydropforcesidr"></a>

##### ✅ `CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr` — 3채널 3구간 세션: 경계 결손 세트 폐기 후 다음 실제 세트가 IDR

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (6,244 ms) · ASan+UBSan ✅ PASS (6,257 ms) · Clang TSan ✅ PASS (6,264 ms) |
| 요구사항 | REQ-3.2, REQ-3.3, REQ-3.7 |
| 불변식 | INV-1, INV-2, INV-3, INV-5 |
| **Given** | 합성 소스 3채널 25 fps, D=2 s, max_sets=150, 채널 0이 tick 50·51(구간 1 첫 두 tick)을 누락 |
| **When** | 실제 Session을 시스템 시계로 끝까지 실행하고 커밋된 run 디렉터리를 재검사 |
| **Then** | 150개 tick이 한 번씩 기록되고 50·51은 missing으로 폐기되어 인코더에 가지 않으며, 구간 1 첫 실제 세트가 모든 채널에서 IDR이고 채널별 프레임 열이 동일, 회계식과 saved_files가 커밋 결과와 일치 |
| 측정 지표 | `channels` = **3** · `segments` = **3** · `expected_sets` = **150** · `accepted_sets` = **148** · `dropped_missing` = **2** · `max_offset_ms` = **0.182543** |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-corepipelinee2e-fourchannelsthreesegmentsboundarydropforcesidr"></a>

##### ✅ `CorePipelineE2E.FourChannelsThreeSegmentsBoundaryDropForcesIdr` — 4채널 3구간 세션: 경계 결손 세트 폐기 후 다음 실제 세트가 IDR

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (6,245 ms) · ASan+UBSan ✅ PASS (6,260 ms) · Clang TSan ✅ PASS (6,274 ms) |
| 요구사항 | REQ-3.2, REQ-3.3, REQ-3.7 |
| 불변식 | INV-1, INV-2, INV-3, INV-5 |
| **Given** | 합성 소스 4채널(최대 채널 수) 25 fps, D=2 s, max_sets=150, 채널 0이 tick 50·51을 누락 |
| **When** | 실제 Session을 시스템 시계로 끝까지 실행하고 커밋된 run 디렉터리를 재검사 |
| **Then** | 4채널 모두 같은 set_id 열을 인코딩하고 구간마다 IDR로 시작하며 .part 잔여물 0, 회계식이 sets.csv와 일치 |
| 측정 지표 | `channels` = **4** · `segments` = **3** · `expected_sets` = **150** · `accepted_sets` = **148** · `dropped_missing` = **2** · `max_offset_ms` = **0.179722** |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-corepipelinee2e-middlesegmentoffsetviolationscommitemptyvideoandreidr"></a>

##### ✅ `CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr` — 2 ms 초과 오프셋 구간은 영상 없이 커밋되고 다음 구간은 IDR로 재시작

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (6,244 ms) · ASan+UBSan ✅ PASS (6,250 ms) · Clang TSan ✅ PASS (6,257 ms) |
| 요구사항 | REQ-3.2, REQ-3.3, REQ-3.7 |
| 불변식 | INV-1, INV-2, INV-3, INV-4 |
| **Given** | 3채널 세션에서 채널 2가 구간 1(tick 50..99) 동안 매 tick 8 ms 늦게 publish |
| **When** | 세션을 끝까지 실행하고 sets.csv·manifest·채널 파일과 StatusBoard를 확인 |
| **Then** | 구간 1의 50세트가 모두 offset(&gt;2,000,000 ns)으로 폐기되어 video_empty=true·채널 파일 없음·센서는 보존, 구간 2는 IDR로 시작하고 max_offset_ms&gt;2로 위반을 숨기지 않음 |
| 측정 지표 | `dropped_offset` = **50** · `accepted_sets` = **100** · `max_offset_ms` = **9.55746** · `p99_offset_ms` = **9.5159** |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-corepipelinee2e-slowsinkbackpressuredropswholesetsandkeepschannelsaligned"></a>

##### ✅ `CorePipelineE2E.SlowSinkBackpressureDropsWholeSetsAndKeepsChannelsAligned` — 저장 단계 정체는 조립기의 세트 단위 overload 폐기로만 나타남

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4,243 ms) · ASan+UBSan ✅ PASS (4,254 ms) · Clang TSan ✅ PASS (4,257 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-1, INV-3, INV-5, INV-6 |
| **Given** | queue_depth=2, storage_capacity=8인 3채널 세션과 세트 20..59마다 40 ms 멈추는 저장 단계 |
| **When** | 세션을 tick 한도까지 실행하고 종료 시 큐를 drain |
| **Then** | 세션이 교착 없이 끝나고 overload 폐기가 생기며(missing/offset 판정 이후), 승인된 세트는 모든 채널에서 인코딩·기록되어 written_sets=accepted_sets, .part 잔여물 0 |
| 측정 지표 | `sink_stalls` = **39** · `accepted_sets` = **69** · `dropped_overload` = **31** |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-corepipelinee2e-backtobacksessionsonsharedboardstartclean"></a>

##### ✅ `CorePipelineE2E.BackToBackSessionsOnSharedBoardStartClean` — 같은 StatusBoard에서 연속 세션이 이전 세션 상태 없이 시작

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (3,492 ms) · ASan+UBSan ✅ PASS (3,481 ms) · Clang TSan ✅ PASS (3,484 ms) |
| 요구사항 | REQ-3.2, REQ-3.7 |
| 불변식 | INV-3, INV-7 |
| **Given** | 프로세스 소유 StatusBoard 하나와, 채널 0이 tick 10·11을 누락하는 첫 세션(50 tick) |
| **When** | 첫 세션 종료 후 같은 보드로 결손 없는 두 번째 세션(25 tick)을 새 자원으로 실행 |
| **Then** | 두 번째 세션의 run_id·expected_sets·dropped·accepted가 자기 run의 sets.csv와만 일치하고 첫 세션의 missing 폐기가 남지 않으며 회계식이 성립 |
| 측정 지표 | `first_dropped_missing` = **2** · `second_expected_sets` = **25** · `second_dropped_missing` = **0** |
| 바이너리 | `sv_integration_core` |

#### 스위트 `SensorSourcesIntegration` — 3/3 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CsvSkipsMalformedRowsWithLineDiagnostics`](#t-sv-integration-core-sensorsourcesintegration-csvskipsmalformedrowswithlinediagnostics) | CsvSensorSource가 손상 행을 줄 번호 진단과 함께 건너뜀 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`CsvAcceptsMeasurementOnlySchema`](#t-sv-integration-core-sensorsourcesintegration-csvacceptsmeasurementonlyschema) | CsvSensorSource가 측정값 4열 스키마를 허용 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SimulatedSensorIsDeterministicPerSeed`](#t-sv-integration-core-sensorsourcesintegration-simulatedsensorisdeterministicperseed) | SimulatedSensorSource(mt19937)는 시드별로 결정적 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-integration-core-sensorsourcesintegration-csvskipsmalformedrowswithlinediagnostics"></a>

##### ✅ `SensorSourcesIntegration.CsvSkipsMalformedRowsWithLineDiagnostics` — CsvSensorSource가 손상 행을 줄 번호 진단과 함께 건너뜀

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 4번째 줄 sample_ns가 숫자가 아닌 6열 센서 CSV |
| **When** | EOF까지 CsvSensorSource::read를 반복 호출 |
| **Then** | 정상 3행만 순서대로 반환되고 valid=0 행은 보존되며 error_count=1, last_error가 4번째 줄을 가리킴 |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-sensorsourcesintegration-csvacceptsmeasurementonlyschema"></a>

##### ✅ `SensorSourcesIntegration.CsvAcceptsMeasurementOnlySchema` — CsvSensorSource가 측정값 4열 스키마를 허용

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | sample_ns부터 시작하는 4열 측정 전용 CSV |
| **When** | CsvSensorSource로 모든 표본을 읽음 |
| **Then** | 2개 표본이 시각·값 그대로 valid=1로 반환되고 오류 수는 0 |
| 바이너리 | `sv_integration_core` |

<a id="t-sv-integration-core-sensorsourcesintegration-simulatedsensorisdeterministicperseed"></a>

##### ✅ `SensorSourcesIntegration.SimulatedSensorIsDeterministicPerSeed` — SimulatedSensorSource(mt19937)는 시드별로 결정적

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 같은 시드 42로 만든 SimulatedSensorSource 두 개 |
| **When** | 100 ms 간격 목표 시각 20개로 각각 read 호출 |
| **Then** | 표본 시각이 목표 시각과 같고 온도·습도·가속도가 유한하며 두 소스 값이 완전히 같음 |
| 바이너리 | `sv_integration_core` |

### `sv_integration_cuda_nvenc`

#### 스위트 `CudaNvenc` — 5/5 PASS · 7,119 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CudaSourceProducesGpuHwFrameWithoutCpuLease`](#t-sv-integration-cuda-nvenc-cudanvenc-cudasourceproducesgpuhwframewithoutcpulease) | NVDEC looping | 2,757 | REQ-3.1 | INV-1 | ⏭️ SKIP | — |
| ✅ PASS | [`NvencH264ZeroCopySegmentSwitchForcesIdrAndStandaloneHeaders`](#t-sv-integration-cuda-nvenc-cudanvenc-nvench264zerocopysegmentswitchforcesidrandstandaloneheaders) | H.264 segment switch | 237 | REQ-3.3 | INV-2 | ⏭️ SKIP | — |
| ✅ PASS | [`NvencHevcZeroCopyProducesValidAnnexBIdr`](#t-sv-integration-cuda-nvenc-cudanvenc-nvenchevczerocopyproducesvalidannexbidr) | HEVC segment switch | 212 | REQ-3.3 | INV-2 | ⏭️ SKIP | — |
| ✅ PASS | [`NvencAcceptsCpuI420`](#t-sv-integration-cuda-nvenc-cudanvenc-nvencacceptscpui420) | CPU input | 287 | REQ-3.3 | INV-2 | ⏭️ SKIP | — |
| ✅ PASS | [`CudaNvencFourChannelSessionEndToEndPassesInspectRun`](#t-sv-integration-cuda-nvenc-cudanvenc-cudanvencfourchannelsessionendtoendpassesinspectrun) | Four channels | 3,626 | REQ-3.1, REQ-3.3 | INV-1, INV-2 | ⏭️ SKIP | — |

<a id="t-sv-integration-cuda-nvenc-cudanvenc-cudasourceproducesgpuhwframewithoutcpulease"></a>

##### ✅ `CudaNvenc.CudaSourceProducesGpuHwFrameWithoutCpuLease` — NVDEC looping

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (2,757 ms) · ASan+UBSan ⏭️ SKIP (103 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | H.264 MP4 |
| **When** | Read three epochs |
| **Then** | CUDA frames with reset sequence |
| 측정 지표 | `gpu_frames` = **900** |
| 바이너리 | `sv_integration_cuda_nvenc` |

<a id="t-sv-integration-cuda-nvenc-cudanvenc-nvench264zerocopysegmentswitchforcesidrandstandaloneheaders"></a>

##### ✅ `CudaNvenc.NvencH264ZeroCopySegmentSwitchForcesIdrAndStandaloneHeaders` — H.264 segment switch

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (237 ms) · ASan+UBSan ⏭️ SKIP (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-2 |
| **Given** | CUDA frames |
| **When** | Skip two ticks |
| **Then** | SPS/PPS and IDR at each start |
| 측정 지표 | `access_units` = **16** · `encoded_bytes` = **1207195** |
| 바이너리 | `sv_integration_cuda_nvenc` |

<a id="t-sv-integration-cuda-nvenc-cudanvenc-nvenchevczerocopyproducesvalidannexbidr"></a>

##### ✅ `CudaNvenc.NvencHevcZeroCopyProducesValidAnnexBIdr` — HEVC segment switch

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (212 ms) · ASan+UBSan ⏭️ SKIP (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-2 |
| **Given** | CUDA frames |
| **When** | Skip two ticks |
| **Then** | VPS/SPS/PPS and IDR at each start |
| 측정 지표 | `access_units` = **16** · `encoded_bytes` = **917663** |
| 바이너리 | `sv_integration_cuda_nvenc` |

<a id="t-sv-integration-cuda-nvenc-cudanvenc-nvencacceptscpui420"></a>

##### ✅ `CudaNvenc.NvencAcceptsCpuI420` — CPU input

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (287 ms) · ASan+UBSan ⏭️ SKIP (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-2 |
| **Given** | I420 lease |
| **When** | Encode and flush |
| **Then** | Standalone frame and returned lease |
| 측정 지표 | `encoded_bytes` = **504** |
| 바이너리 | `sv_integration_cuda_nvenc` |

<a id="t-sv-integration-cuda-nvenc-cudanvenc-cudanvencfourchannelsessionendtoendpassesinspectrun"></a>

##### ✅ `CudaNvenc.CudaNvencFourChannelSessionEndToEndPassesInspectRun` — Four channels

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (3,626 ms) · ASan+UBSan ⏭️ SKIP (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.3 |
| 불변식 | INV-1, INV-2 |
| **Given** | NVDEC and NVENC |
| **When** | Record two segments |
| **Then** | Aligned decodable channels |
| 측정 지표 | `segments` = **2** · `accepted_sets` = **60** · `dropped_missing` = **0** · `dropped_timeout` = **0** · `dropped_overload` = **0** · `dropped_offset` = **0** · `max_offset_ms` = **0.207009** |
| 바이너리 | `sv_integration_cuda_nvenc` |

### `sv_integration_ffmpeg`

#### 스위트 `FfmpegAvailability` — 1/1 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`Linked`](#t-sv-integration-ffmpeg-ffmpegavailability-linked) | Native decoder | 0 | REQ-3.1 | INV-1 | ✅ PASS | — |

<a id="t-sv-integration-ffmpeg-ffmpegavailability-linked"></a>

##### ✅ `FfmpegAvailability.Linked` — Native decoder

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | FFmpeg linked |
| **When** | Query backend |
| **Then** | Available |
| 바이너리 | `sv_integration_ffmpeg` |

#### 스위트 `FfmpegBackend` — 4/4 PASS · 1,268 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`MjpegMetadataPoolPressureAndStop`](#t-sv-integration-ffmpeg-ffmpegbackend-mjpegmetadatapoolpressureandstop) | File source contract | 10 | REQ-3.1 | INV-1 | ✅ PASS | — |
| ✅ PASS | [`DelayedFramesAndSixEpochs`](#t-sv-integration-ffmpeg-ffmpegbackend-delayedframesandsixepochs) | H.264 rewind | 115 | REQ-3.1 | INV-1 | ✅ PASS | — |
| ✅ PASS | [`InvalidInputs`](#t-sv-integration-ffmpeg-ffmpegbackend-invalidinputs) | Input validation | 57 | REQ-3.1 | INV-1 | ✅ PASS | — |
| ✅ PASS | [`ThreeChannel1080pSession`](#t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession) | 1080p recording | 1,086 | REQ-3.1, REQ-3.2, REQ-3.3 | INV-1, INV-2 | ✅ PASS | — |

<a id="t-sv-integration-ffmpeg-ffmpegbackend-mjpegmetadatapoolpressureandstop"></a>

##### ✅ `FfmpegBackend.MjpegMetadataPoolPressureAndStop` — File source contract

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (10 ms) · ASan+UBSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | One buffer and MJPEG input |
| **When** | Hold the first lease and request another frame |
| **Then** | Missing advances the sequence and stop ends reads |
| 바이너리 | `sv_integration_ffmpeg` |

<a id="t-sv-integration-ffmpeg-ffmpegbackend-delayedframesandsixepochs"></a>

##### ✅ `FfmpegBackend.DelayedFramesAndSixEpochs` — H.264 rewind

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (115 ms) · ASan+UBSan ✅ PASS (79 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | Nine barcoded frames with B-frames |
| **When** | Decode six epochs |
| **Then** | Every barcode, timestamp and first frame repeats exactly |
| 측정 지표 | `max_wrap_ms` = **0.912431** |
| 바이너리 | `sv_integration_ffmpeg` |

<a id="t-sv-integration-ffmpeg-ffmpegbackend-invalidinputs"></a>

##### ✅ `FfmpegBackend.InvalidInputs` — Input validation

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (57 ms) · ASan+UBSan ✅ PASS (79 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | Missing file, wrong dimensions or 4:4:4 input |
| **When** | Read frame |
| **Then** | SourceError without consuming a lease |
| 바이너리 | `sv_integration_ffmpeg` |

<a id="t-sv-integration-ffmpeg-ffmpegbackend-threechannel1080psession"></a>

##### ✅ `FfmpegBackend.ThreeChannel1080pSession` — 1080p recording

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1,086 ms) · ASan+UBSan ✅ PASS (1,736 ms) |
| 요구사항 | REQ-3.1, REQ-3.2, REQ-3.3 |
| 불변식 | INV-1, INV-2 |
| **Given** | Three single-thread decoders |
| **When** | Record through x264 and inspect segments |
| **Then** | All frames aligned and decodable with no partial files |
| 측정 지표 | `accepted_sets` = **9** |
| 바이너리 | `sv_integration_ffmpeg` |

### `sv_integration_gstreamer`

#### 스위트 `GStreamerBackend` — 2/2 PASS · 1,478 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`Available`](#t-sv-integration-gstreamer-gstreamerbackend-available) | GStreamer availability | 0 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`ThreeChannelSession`](#t-sv-integration-gstreamer-gstreamerbackend-threechannelsession) | GStreamer to x264 session | 1,478 | REQ-3.1, REQ-3.3, REQ-3.7 | INV-1, INV-2 | ✅ PASS | — |

<a id="t-sv-integration-gstreamer-gstreamerbackend-available"></a>

##### ✅ `GStreamerBackend.Available` — GStreamer availability

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | GStreamer build |
| **When** | Query backend |
| **Then** | Available |
| 바이너리 | `sv_integration_gstreamer` |

<a id="t-sv-integration-gstreamer-gstreamerbackend-threechannelsession"></a>

##### ✅ `GStreamerBackend.ThreeChannelSession` — GStreamer to x264 session

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1,478 ms) · ASan+UBSan ✅ PASS (1,519 ms) |
| 요구사항 | REQ-3.1, REQ-3.3, REQ-3.7 |
| 불변식 | INV-1, INV-2 |
| **Given** | Three channels at 25 fps |
| **When** | Record 30 frames to EOF |
| **Then** | Two aligned segments with SPS/PPS and IDR |
| 측정 지표 | `accepted_sets` = **30** |
| 바이너리 | `sv_integration_gstreamer` |

#### 스위트 `GStreamerFile` — 6/6 PASS · 81 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`SimulationContract`](#t-sv-integration-gstreamer-gstreamerfile-simulationcontract) | File source contract | 10 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`FiniteStream`](#t-sv-integration-gstreamer-gstreamerfile-finitestream) | Finite playback | 12 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`RejectsDimensionMismatch`](#t-sv-integration-gstreamer-gstreamerfile-rejectsdimensionmismatch) | Dimension validation | 9.0 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`ReportsDecodeFailure`](#t-sv-integration-gstreamer-gstreamerfile-reportsdecodefailure) | Decoder errors | 18 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`RequestCancellation`](#t-sv-integration-gstreamer-gstreamerfile-requestcancellation) | Read cancellation | 9.0 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`RewindPreservesPixels`](#t-sv-integration-gstreamer-gstreamerfile-rewindpreservespixels) | Looping playback | 23 | REQ-3.1 | INV-6 | ✅ PASS | — |

<a id="t-sv-integration-gstreamer-gstreamerfile-simulationcontract"></a>

##### ✅ `GStreamerFile.SimulationContract` — File source contract

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (10 ms) · ASan+UBSan ✅ PASS (15 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | One pool slot |
| **When** | Hold a frame, release and stop |
| **Then** | The missing frame advances the stream and stop yields EOF |
| 바이너리 | `sv_integration_gstreamer` |

<a id="t-sv-integration-gstreamer-gstreamerfile-finitestream"></a>

##### ✅ `GStreamerFile.FiniteStream` — Finite playback

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (12 ms) · ASan+UBSan ✅ PASS (16 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Ten frames |
| **When** | Drain without looping |
| **Then** | EOF after ten frames |
| 바이너리 | `sv_integration_gstreamer` |

<a id="t-sv-integration-gstreamer-gstreamerfile-rejectsdimensionmismatch"></a>

##### ✅ `GStreamerFile.RejectsDimensionMismatch` — Dimension validation

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Wrong width |
| **When** | Read a frame |
| **Then** | Source error |
| 바이너리 | `sv_integration_gstreamer` |

<a id="t-sv-integration-gstreamer-gstreamerfile-reportsdecodefailure"></a>

##### ✅ `GStreamerFile.ReportsDecodeFailure` — Decoder errors

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (18 ms) · ASan+UBSan ✅ PASS (31 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Invalid media |
| **When** | Read a looping file |
| **Then** | Source error |
| 바이너리 | `sv_integration_gstreamer` |

<a id="t-sv-integration-gstreamer-gstreamerfile-requestcancellation"></a>

##### ✅ `GStreamerFile.RequestCancellation` — Read cancellation

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (12 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Active playback |
| **When** | Cancel the request |
| **Then** | EOF |
| 바이너리 | `sv_integration_gstreamer` |

<a id="t-sv-integration-gstreamer-gstreamerfile-rewindpreservespixels"></a>

##### ✅ `GStreamerFile.RewindPreservesPixels` — Looping playback

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (23 ms) · ASan+UBSan ✅ PASS (35 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-6 |
| **Given** | Ten barcoded frames |
| **When** | Read five epochs |
| **Then** | Frame zero repeats byte for byte and the barcode matches each sequence |
| 측정 지표 | `max_wrap_ms` = **0.658223** |
| 바이너리 | `sv_integration_gstreamer` |

### `sv_integration_media`

#### 스위트 `FileSourceIntegration` — 3/3 PASS · 54 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`LoopIncrementsEpochResetsSeqAndKeepsOriginalBarcode`](#t-sv-integration-media-filesourceintegration-loopincrementsepochresetsseqandkeepsoriginalbarcode) | 파일 소스 반복 재생: epoch 증가, seq 초기화, 원본 바코드 유지 | 18 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`WithoutLoopEndsWithEof`](#t-sv-integration-media-filesourceintegration-withoutloopendswitheof) | 반복 없는 파일 소스는 마지막 프레임 뒤 EOF | 10 | REQ-3.1 | — | ✅ PASS | — |
| ✅ PASS | [`LoopRewindPreservesFrameZeroPixelsAcrossEpochs`](#t-sv-integration-media-filesourceintegration-looprewindpreservesframezeropixelsacrossepochs) | 파일 소스 반복 되감기가 전 에포크에서 프레임 0 픽셀을 보존하고 재오픈 지연을 피함 | 26 | REQ-3.1 | INV-6 | ✅ PASS | — |

<a id="t-sv-integration-media-filesourceintegration-loopincrementsepochresetsseqandkeepsoriginalbarcode"></a>

##### ✅ `FileSourceIntegration.LoopIncrementsEpochResetsSeqAndKeepsOriginalBarcode` — 파일 소스 반복 재생: epoch 증가, seq 초기화, 원본 바코드 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (18 ms) · ASan+UBSan ✅ PASS (30 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 바코드가 그려진 10프레임 MJPG AVI와 loop=true 파일 소스 |
| **When** | 미래 목표 시각으로 25 tick을 읽음 |
| **Then** | source_epoch=tick/10, source_seq=tick%10이고 ready_ns만 찍히며 publish_ns는 비어 있고 원본 바코드(epoch 0)가 유지 |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-filesourceintegration-withoutloopendswitheof"></a>

##### ✅ `FileSourceIntegration.WithoutLoopEndsWithEof` — 반복 없는 파일 소스는 마지막 프레임 뒤 EOF

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (10 ms) · ASan+UBSan ✅ PASS (16 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 10프레임 MJPG AVI와 loop=false 파일 소스 |
| **When** | 최대 20 tick을 읽음 |
| **Then** | 정확히 10프레임 뒤 Eof를 반환 |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-filesourceintegration-looprewindpreservesframezeropixelsacrossepochs"></a>

##### ✅ `FileSourceIntegration.LoopRewindPreservesFrameZeroPixelsAcrossEpochs` — 파일 소스 반복 되감기가 전 에포크에서 프레임 0 픽셀을 보존하고 재오픈 지연을 피함

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (26 ms) · ASan+UBSan ✅ PASS (45 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-6 |
| **Given** | 바코드가 그려진 10프레임 MJPG AVI와 loop=true 파일 소스 |
| **When** | 6회전(60 tick) 동안 슬롯을 즉시 반납하며 연속 읽고 경계 읽기 지연과 프레임 0 바이트를 비교 |
| **Then** | 모든 에포크에서 프레임 0 픽셀과 바코드가 동일하며 source_epoch·source_seq가 정확히 갱신됨 |
| 측정 지표 | `epochs_verified` = **6** · `max_wrap_ms` = **0.425555** |
| 바이너리 | `sv_integration_media` |

#### 스위트 `LatestFrameGrabberIntegration` — 6/6 PASS · 309 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`TraitsReportHostObservationWithoutExposureVerification`](#t-sv-integration-media-latestframegrabberintegration-traitsreporthostobservationwithoutexposureverification) | 실시간 입력은 host_observation·노출 미검증으로 정직하게 보고 | 0 | REQ-3.1, REQ-3.2 | INV-4 | ✅ PASS | — |
| ✅ PASS | [`EmptySlotYieldsMissing`](#t-sv-integration-media-latestframegrabberintegration-emptyslotyieldsmissing) | 최신 프레임 슬롯이 비어 있으면 Missing | 0 | REQ-3.1, REQ-3.2 | — | ✅ PASS | — |
| ✅ PASS | [`DeliversLatestFrameOnceAndNeverRepeatsIt`](#t-sv-integration-media-latestframegrabberintegration-deliverslatestframeonceandneverrepeatsit) | 최신 프레임은 한 번만 전달되고 반복되지 않음 | 32 | REQ-3.1, REQ-3.2 | — | ✅ PASS | — |
| ✅ PASS | [`OverwritesUnconsumedFramesAndServesTheNewest`](#t-sv-integration-media-latestframegrabberintegration-overwritesunconsumedframesandservesthenewest) | 소비되지 않은 프레임은 덮어쓰고 최신 프레임을 제공 | 33 | REQ-3.1, REQ-3.2 | — | ✅ PASS | — |
| ✅ PASS | [`ExpiresFramesOlderThanTwoPeriods`](#t-sv-integration-media-latestframegrabberintegration-expiresframesolderthantwoperiods) | 두 주기보다 오래된 라이브 프레임은 만료 | 192 | REQ-3.1, REQ-3.2 | INV-4 | ✅ PASS | — |
| ✅ PASS | [`StopReleasesBlockedReaderAndGrabberPromptly`](#t-sv-integration-media-latestframegrabberintegration-stopreleasesblockedreaderandgrabberpromptly) | 정지 요청이 대기 중인 reader와 grabber를 즉시 해제 | 52 | REQ-3.1, REQ-3.2 | INV-6 | ✅ PASS | — |

<a id="t-sv-integration-media-latestframegrabberintegration-traitsreporthostobservationwithoutexposureverification"></a>

##### ✅ `LatestFrameGrabberIntegration.TraitsReportHostObservationWithoutExposureVerification` — 실시간 입력은 host_observation·노출 미검증으로 정직하게 보고

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | 블로킹 라이브 소스를 감싼 LatestFrameGrabber |
| **When** | traits()를 조회 |
| **Then** | sync_basis=host_observation, exposure_verified=false, live=true |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-latestframegrabberintegration-emptyslotyieldsmissing"></a>

##### ✅ `LatestFrameGrabberIntegration.EmptySlotYieldsMissing` — 최신 프레임 슬롯이 비어 있으면 Missing

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | — |
| **Given** | 아직 프레임을 게시하지 않은 라이브 소스 |
| **When** | 목표 시각에 read() 호출 |
| **Then** | 대기 없이 Missing을 반환 |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-latestframegrabberintegration-deliverslatestframeonceandneverrepeatsit"></a>

##### ✅ `LatestFrameGrabberIntegration.DeliversLatestFrameOnceAndNeverRepeatsIt` — 최신 프레임은 한 번만 전달되고 반복되지 않음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (32 ms) · ASan+UBSan ✅ PASS (34 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | — |
| **Given** | 바코드 seq=7 프레임 하나를 게시한 라이브 소스 |
| **When** | read()를 연속 두 번 호출 |
| **Then** | 첫 호출은 seq=7 프레임과 host arrival 시각을, 두 번째 호출은 Missing을 반환 |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-latestframegrabberintegration-overwritesunconsumedframesandservesthenewest"></a>

##### ✅ `LatestFrameGrabberIntegration.OverwritesUnconsumedFramesAndServesTheNewest` — 소비되지 않은 프레임은 덮어쓰고 최신 프레임을 제공

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (33 ms) · ASan+UBSan ✅ PASS (34 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | — |
| **Given** | 소비 없이 프레임 1, 2, 3을 연속 게시한 라이브 소스 |
| **When** | overwritten() 카운터를 확인하고 read() 호출 |
| **Then** | overwritten이 2 증가하고 seq=3 프레임이 전달됨 |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-latestframegrabberintegration-expiresframesolderthantwoperiods"></a>

##### ✅ `LatestFrameGrabberIntegration.ExpiresFramesOlderThanTwoPeriods` — 두 주기보다 오래된 라이브 프레임은 만료

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (192 ms) · ASan+UBSan ✅ PASS (194 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | 게시 후 3 주기(120 ms) 동안 소비되지 않은 프레임 |
| **When** | read() 호출 후 새 프레임을 게시하고 다시 read() 호출 |
| **Then** | 오래된 프레임은 Missing으로 거부되고 새 프레임(seq=6)은 정상 전달 |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-latestframegrabberintegration-stopreleasesblockedreaderandgrabberpromptly"></a>

##### ✅ `LatestFrameGrabberIntegration.StopReleasesBlockedReaderAndGrabberPromptly` — 정지 요청이 대기 중인 reader와 grabber를 즉시 해제

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (52 ms) · ASan+UBSan ✅ PASS (52 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | INV-6 |
| **Given** | 10 s 뒤 목표를 기다리는 reader와 라이브 소스 안에서 블로킹된 grabber 스레드 |
| **When** | StopState::request_stop() 후 grabber를 정지·파괴 |
| **Then** | reader가 2 s 안에 프레임 없이 반환되고 grabber 종료도 2 s 안에 끝나 교착이 없음 |
| 측정 지표 | `grabber_shutdown_ms` = **0.107739** |
| 바이너리 | `sv_integration_media` |

#### 스위트 `MediaSessionE2E` — 2/2 PASS · 1,632 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`PreserveCommitsDecodableSurvivorsAndStrictDropsAll`](#t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall) | One channel drops out and recovers | 164 | REQ-3.2, REQ-3.3 | INV-1, INV-2, INV-5 | ✅ PASS | — |
| ✅ PASS | [`FileSourcesCsvSensorAndX264CommitDecodableSegments`](#t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments) | 파일 3채널 + CSV 센서 + x264 + SegmentWriter 종단 세션 | 1,468 | REQ-3.1, REQ-3.2, REQ-3.3, REQ-3.7 | INV-1, INV-2, INV-3, INV-5 | ✅ PASS | — |

<a id="t-sv-integration-media-mediasessione2e-preservecommitsdecodablesurvivorsandstrictdropsall"></a>

##### ✅ `MediaSessionE2E.PreserveCommitsDecodableSurvivorsAndStrictDropsAll` — One channel drops out and recovers

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (164 ms) · ASan+UBSan ✅ PASS (271 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-1, INV-2, INV-5 |
| **Given** | Four synthetic channels with channel 1 missing for the first segment and the next tick |
| **When** | Record two segments with strict and preserve policies |
| **Then** | Preserve writes all surviving tracks and each file decodes independently |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-mediasessione2e-filesourcescsvsensorandx264commitdecodablesegments"></a>

##### ✅ `MediaSessionE2E.FileSourcesCsvSensorAndX264CommitDecodableSegments` — 파일 3채널 + CSV 센서 + x264 + SegmentWriter 종단 세션

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1,468 ms) · ASan+UBSan ✅ PASS (1,508 ms) |
| 요구사항 | REQ-3.1, REQ-3.2, REQ-3.3, REQ-3.7 |
| 불변식 | INV-1, INV-2, INV-3, INV-5 |
| **Given** | 30프레임 AVI 3채널, 10 Hz CSV 센서, 실제 x264, D=1 s |
| **When** | 가장 짧은 EOF로 세션이 스스로 끝날 때까지 실행하고 커밋된 run을 재검사 |
| **Then** | 2개 구간이 커밋되고(.part 0) 각 .h264가 SPS/PPS+IDR로 시작하며 프레임 열이 tick과 일치, 센서 행이 기록되고 StatusBoard 회계·saved_files가 디스크와 일치 |
| 측정 지표 | `segments` = **2** · `expected_sets` = **30** · `accepted_sets` = **30** · `sensor_rows` = **12** · `max_offset_ms` = **0.207885** |
| 바이너리 | `sv_integration_media` |

#### 스위트 `X264Encoder` — 2/2 PASS · 144 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`SegmentSwitchForcesIdrAndCopiesNals320x240`](#t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals320x240) | x264: 구간 전환 시 IDR 강제와 NAL 복사 (320x240) | 16 | REQ-3.3 | INV-2 | ✅ PASS | — |
| ✅ PASS | [`SegmentSwitchForcesIdrAndCopiesNals1920x1080`](#t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals1920x1080) | x264: 구간 전환 시 IDR 강제와 NAL 복사 (1920x1080) | 128 | REQ-3.3 | INV-2 | ✅ PASS | — |

<a id="t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals320x240"></a>

##### ✅ `X264Encoder.SegmentSwitchForcesIdrAndCopiesNals320x240` — x264: 구간 전환 시 IDR 강제와 NAL 복사 (320x240)

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (16 ms) · ASan+UBSan ✅ PASS (26 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-2 |
| **Given** | 실제 libx264 인코더, 구간 0 프레임 20개, 경계에서 폐기된 2 tick, 구간 1 프레임 20개 |
| **When** | 프레임마다 encode() 후 flush()를 두 번 호출 |
| **Then** | 입력 1개당 AU 1개가 입력 순서대로 나오고 첫 AU와 구간 1 첫 실제 tick이 SPS/PPS+IDR로 시작, 이후 encode가 이전 AU 바이트를 바꾸지 않으며 입력 lease를 모두 반환 |
| 측정 지표 | `access_units` = **40** · `idr_units` = **2** · `encoded_bytes` = **154742** |
| 바이너리 | `sv_integration_media` |

<a id="t-sv-integration-media-x264encoder-segmentswitchforcesidrandcopiesnals1920x1080"></a>

##### ✅ `X264Encoder.SegmentSwitchForcesIdrAndCopiesNals1920x1080` — x264: 구간 전환 시 IDR 강제와 NAL 복사 (1920x1080)

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (128 ms) · ASan+UBSan ✅ PASS (212 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-2 |
| **Given** | 실제 libx264 인코더와 2 MP(1920x1080) 프레임 6+6개, 경계 폐기 2 tick |
| **When** | 프레임마다 encode() 후 flush()를 두 번 호출 |
| **Then** | 구간 1 첫 실제 tick이 단독 디코딩 가능한 SPS/PPS+IDR로 시작하고 keyframe 플래그가 IDR 슬라이스와 일치 |
| 측정 지표 | `access_units` = **12** · `idr_units` = **2** · `encoded_bytes` = **2228467** |
| 바이너리 | `sv_integration_media` |

### `sv_integration_net`

#### 스위트 `NetworkIntegration` — 3/4 PASS · 1,459 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ⏭️ SKIP | [`RemoteControlCanBeDisabledWithoutLosingStatus`](#t-sv-integration-net-networkintegration-remotecontrolcanbedisabledwithoutlosingstatus) | MQTT control | 0 | REQ-3.5 | — | ⏭️ SKIP | — |
| ✅ PASS | [`HttpPostToRefusedPortFailsWithoutThrowing`](#t-sv-integration-net-networkintegration-httpposttorefusedportfailswithoutthrowing) | 연결 거부된 HTTP POST는 제한 시간 안에 실패를 반환 | 0 | REQ-3.4 | INV-6 | ✅ PASS | — |
| ✅ PASS | [`StatusReporterCountsHttpFailuresWithoutPropagating`](#t-sv-integration-net-networkintegration-statusreportercountshttpfailureswithoutpropagating) | StatusReporter는 HTTP 실패를 세기만 하고 전파하지 않음 | 20 | REQ-3.4 | INV-6 | ✅ PASS | — |
| ✅ PASS | [`StatusBodyFromRealSessionReportsOnlyCommittedFiles`](#t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles) | 실제 세션의 상태 본문은 커밋된 파일만 보고 | 1,439 | REQ-3.4, REQ-3.6, REQ-3.7 | INV-3, INV-5 | ✅ PASS | — |

<a id="t-sv-integration-net-networkintegration-remotecontrolcanbedisabledwithoutlosingstatus"></a>

##### ⏭️ `NetworkIntegration.RemoteControlCanBeDisabledWithoutLosingStatus` — MQTT control

| 항목 | 내용 |
|---|---|
| 상태 | Release ⏭️ SKIP (0 ms) · ASan+UBSan ⏭️ SKIP (0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | Isolated broker |
| **When** | Send both topics |
| **Then** | Status remains available |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-networkintegration-httpposttorefusedportfailswithoutthrowing"></a>

##### ✅ `NetworkIntegration.HttpPostToRefusedPortFailsWithoutThrowing` — 연결 거부된 HTTP POST는 제한 시간 안에 실패를 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (2.0 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | INV-6 |
| **Given** | 아무도 듣지 않는 127.0.0.1:1/status로 설정한 libcurl 클라이언트 |
| **When** | 상태 스냅샷을 두 번 POST |
| **Then** | 두 번 모두 예외 없이 false를 반환하고 연결 2 s/전체 4 s 제한으로 5 s 안에 끝나며 클라이언트는 재사용 가능 |
| 측정 지표 | `refused_post_ms` = **0.190182** |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-networkintegration-statusreportercountshttpfailureswithoutpropagating"></a>

##### ✅ `NetworkIntegration.StatusReporterCountsHttpFailuresWithoutPropagating` — StatusReporter는 HTTP 실패를 세기만 하고 전파하지 않음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (20 ms) · ASan+UBSan ✅ PASS (20 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | INV-6 |
| **Given** | 연결 거부 엔드포인트를 쓰는 실제 HTTP 클라이언트와 25 s 주기 StatusReporter |
| **When** | reporter를 시작해 부팅 보고(H0)를 보낸 뒤 stop() |
| **Then** | http_failures가 1 이상 증가하고 예외 없이 정지 |
| 측정 지표 | `http_failures` = **1** |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-networkintegration-statusbodyfromrealsessionreportsonlycommittedfiles"></a>

##### ✅ `NetworkIntegration.StatusBodyFromRealSessionReportsOnlyCommittedFiles` — 실제 세션의 상태 본문은 커밋된 파일만 보고

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1,439 ms) · ASan+UBSan ✅ PASS (1,446 ms) |
| 요구사항 | REQ-3.4, REQ-3.6, REQ-3.7 |
| 불변식 | INV-3, INV-5 |
| **Given** | 합성 3채널 30 tick 세션 실행 후의 StatusBoard |
| **When** | next_report()로 발신 스냅샷을 만들어 status_json으로 직렬화 |
| **Then** | 스키마가 유효하고 .part 경로가 없으며 saved_files가 커밋된 구간의 실제 파일·크기와 일치, status_seq는 단조 증가 |
| 측정 지표 | `saved_files` = **12** · `status_seq` = **1** |
| 바이너리 | `sv_integration_net` |

#### 스위트 `ParseCommand` — 3/3 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`AcceptsStartAndStopWithOptionalTargetBootSeq`](#t-sv-integration-net-parsecommand-acceptsstartandstopwithoptionaltargetbootseq) | video/control start·stop 명령과 선택적 target_boot_seq 해석 | 0 | REQ-3.5, REQ-3.6 | — | ✅ PASS | — |
| ✅ PASS | [`CollectorTargetIsOptionalAndStrict`](#t-sv-integration-net-parsecommand-collectortargetisoptionalandstrict) | Collector target | 0 | REQ-3.5 | — | ✅ PASS | — |
| ✅ PASS | [`RejectsMalformedPayloadsWithoutThrowing`](#t-sv-integration-net-parsecommand-rejectsmalformedpayloadswithoutthrowing) | 잘못된 제어 페이로드는 예외 없이 거부 | 0 | REQ-3.5, REQ-3.6 | — | ✅ PASS | — |

<a id="t-sv-integration-net-parsecommand-acceptsstartandstopwithoptionaltargetbootseq"></a>

##### ✅ `ParseCommand.AcceptsStartAndStopWithOptionalTargetBootSeq` — video/control start·stop 명령과 선택적 target_boot_seq 해석

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | — |
| **Given** | start(target_boot_seq=7), stop, 공백이 섞인 start 페이로드 |
| **When** | sv::parse_command 호출 |
| **Then** | action·command_id·target_boot_seq가 정확히 해석되고 target_boot_seq가 없으면 비어 있음 |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-parsecommand-collectortargetisoptionalandstrict"></a>

##### ✅ `ParseCommand.CollectorTargetIsOptionalAndStrict` — Collector target

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | JSON command |
| **When** | Parse |
| **Then** | Reject malformed targets |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-parsecommand-rejectsmalformedpayloadswithoutthrowing"></a>

##### ✅ `ParseCommand.RejectsMalformedPayloadsWithoutThrowing` — 잘못된 제어 페이로드는 예외 없이 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | — |
| **Given** | 빈 문자열·비JSON·알 수 없는 명령·대문자·빈 ID·음수/문자열/실수 boot_seq 등 14개 페이로드 |
| **When** | sv::parse_command 호출 |
| **Then** | 모두 예외 없이 nullopt를 반환 |
| 바이너리 | `sv_integration_net` |

#### 스위트 `StatusJson` — 4/4 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`FullSnapshotMatchesContractSchemaAndValues`](#t-sv-integration-net-statusjson-fullsnapshotmatchescontractschemaandvalues) | 상태 JSON이 서버 계약 스키마·값과 일치 | 0 | REQ-3.4, REQ-3.6 | INV-3, INV-4 | ✅ PASS | — |
| ✅ PASS | [`DefaultSnapshotPrintsNullsForUnavailableValues`](#t-sv-integration-net-statusjson-defaultsnapshotprintsnullsforunavailablevalues) | 측정값이 없으면 nullable 필드를 null로 출력 | 0 | REQ-3.4, REQ-3.6 | — | ✅ PASS | — |
| ✅ PASS | [`StatesAndSyncBasesAreLowercaseContractStrings`](#t-sv-integration-net-statusjson-statesandsyncbasesarelowercasecontractstrings) | state와 sync_basis는 소문자 계약 문자열 | 0 | REQ-3.4, REQ-3.5, REQ-3.6 | INV-4 | ✅ PASS | — |
| ✅ PASS | [`EscapesStringsIntoValidJson`](#t-sv-integration-net-statusjson-escapesstringsintovalidjson) | 문자열 필드를 올바른 JSON으로 이스케이프 | 0 | REQ-3.4, REQ-3.6 | — | ✅ PASS | — |

<a id="t-sv-integration-net-statusjson-fullsnapshotmatchescontractschemaandvalues"></a>

##### ✅ `StatusJson.FullSnapshotMatchesContractSchemaAndValues` — 상태 JSON이 서버 계약 스키마·값과 일치

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | INV-3, INV-4 |
| **Given** | 모든 필드가 채워진 StatusSnapshot |
| **When** | sv::status_json으로 직렬화해 파싱 |
| **Then** | CONTRACTS.md 상태 본문의 모든 필드·타입이 존재하고 max/p99 오프셋, dropped 4종, 회계 값이 그대로 공개 |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-statusjson-defaultsnapshotprintsnullsforunavailablevalues"></a>

##### ✅ `StatusJson.DefaultSnapshotPrintsNullsForUnavailableValues` — 측정값이 없으면 nullable 필드를 null로 출력

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | — |
| **Given** | 기본값 StatusSnapshot(첫 start 이전) |
| **When** | 상태 JSON으로 직렬화 |
| **Then** | state=idle, run_id="", http_failures=0이고 명령·오류·센서·prefetch 필드는 생략이 아니라 null |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-statusjson-statesandsyncbasesarelowercasecontractstrings"></a>

##### ✅ `StatusJson.StatesAndSyncBasesAreLowercaseContractStrings` — state와 sync_basis는 소문자 계약 문자열

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (6.0 ms) |
| 요구사항 | REQ-3.4, REQ-3.5, REQ-3.6 |
| 불변식 | INV-4 |
| **Given** | 5개 수집기 상태와 4개 동기화 근거 값 |
| **When** | 각 값으로 상태 JSON을 직렬화 |
| **Then** | idle/starting/running/stopping/failed 및 simulation/host_observation/source_clock/hardware로 정확히 출력 |
| 바이너리 | `sv_integration_net` |

<a id="t-sv-integration-net-statusjson-escapesstringsintovalidjson"></a>

##### ✅ `StatusJson.EscapesStringsIntoValidJson` — 문자열 필드를 올바른 JSON으로 이스케이프

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | — |
| **Given** | 따옴표·역슬래시·개행·제어 문자가 든 collector_id와 last_error |
| **When** | 상태 JSON으로 직렬화해 파싱 |
| **Then** | 파싱이 성공하고 원래 문자열이 그대로 복원 |
| 바이너리 | `sv_integration_net` |

### `sv_unit_bounded_queue`

#### 스위트 `BoundedQueue` — 8/8 PASS · 270 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ZeroCapacityIsRejected`](#t-sv-unit-bounded-queue-boundedqueue-zerocapacityisrejected) | 용량 0 큐 거부 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FifoOrderAndCapacityBoundary`](#t-sv-unit-bounded-queue-boundedqueue-fifoorderandcapacityboundary) | FIFO 순서와 용량 경계 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MoveOnlyPayload`](#t-sv-unit-bounded-queue-boundedqueue-moveonlypayload) | 이동 전용 페이로드 지원 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PopUntilReturnsImmediatelyForPastDeadline`](#t-sv-unit-bounded-queue-boundedqueue-popuntilreturnsimmediatelyforpastdeadline) | 지난 마감 pop_until 즉시 반환 | 0 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`CloseDrainsThenReportsEnd`](#t-sv-unit-bounded-queue-boundedqueue-closedrainsthenreportsend) | close는 잔여 원소 소진 후 종료 | 0 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AbortDiscardsQueuedItems`](#t-sv-unit-bounded-queue-boundedqueue-abortdiscardsqueueditems) | abort는 대기 원소 폐기 | 0 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ShutdownIsIdempotent`](#t-sv-unit-bounded-queue-boundedqueue-shutdownisidempotent) | 종료 연산 멱등성 | 0 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MultiProducerMultiConsumerPreservesEveryItem`](#t-sv-unit-bounded-queue-boundedqueue-multiproducermulticonsumerpreserveseveryitem) | 다중 생산자·소비자 원소 보존 | 270 | REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-bounded-queue-boundedqueue-zerocapacityisrejected"></a>

##### ✅ `BoundedQueue.ZeroCapacityIsRejected` — 용량 0 큐 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 용량 0 |
| **When** | BoundedQueue 생성 |
| **Then** | std::invalid_argument 발생 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-fifoorderandcapacityboundary"></a>

##### ✅ `BoundedQueue.FifoOrderAndCapacityBoundary` — FIFO 순서와 용량 경계

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 용량 3 큐 |
| **When** | 3개 push 후 초과 try_push, 이후 pop |
| **Then** | 초과 push는 false, 꺼낸 순서는 1,2,3,4 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-moveonlypayload"></a>

##### ✅ `BoundedQueue.MoveOnlyPayload` — 이동 전용 페이로드 지원

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | unique_ptr&lt;int&gt; 큐 |
| **When** | push 후 pop |
| **Then** | 값 7이 손실 없이 전달 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-popuntilreturnsimmediatelyforpastdeadline"></a>

##### ✅ `BoundedQueue.PopUntilReturnsImmediatelyForPastDeadline` — 지난 마감 pop_until 즉시 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 빈 큐와 1초 전 마감 |
| **When** | pop_until 두 번(빈 큐, 원소 1개) |
| **Then** | 빈 큐는 즉시 nullopt, 원소가 있으면 즉시 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-closedrainsthenreportsend"></a>

##### ✅ `BoundedQueue.CloseDrainsThenReportsEnd` — close는 잔여 원소 소진 후 종료

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 원소 2개가 든 큐 |
| **When** | close() 후 push·pop·pop_until |
| **Then** | push 거부, 기존 원소 2개 반환 후 nullopt, 1시간 pop_until도 즉시 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-abortdiscardsqueueditems"></a>

##### ✅ `BoundedQueue.AbortDiscardsQueuedItems` — abort는 대기 원소 폐기

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 원소 2개가 든 큐 |
| **When** | abort() 후 pop·push |
| **Then** | 크기 0, pop은 nullopt, push 거부 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-shutdownisidempotent"></a>

##### ✅ `BoundedQueue.ShutdownIsIdempotent` — 종료 연산 멱등성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 용량 1 큐 |
| **When** | close·close·abort·abort 연속 호출 |
| **Then** | aborted 상태이며 pop은 nullopt |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-boundedqueue-multiproducermulticonsumerpreserveseveryitem"></a>

##### ✅ `BoundedQueue.MultiProducerMultiConsumerPreservesEveryItem` — 다중 생산자·소비자 원소 보존

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (270 ms) · ASan+UBSan ✅ PASS (314 ms) · Clang TSan ✅ PASS (324 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 용량 8 큐, 생산자 4×2,500개, 소비자 4 |
| **When** | 전부 push 후 close |
| **Then** | 0~9,999 모든 원소가 정확히 한 번씩 수신 |
| 바이너리 | `sv_unit_bounded_queue` |

#### 스위트 `CloseAndAbort/BoundedQueueShutdown` — 8/8 PASS · 403 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`WakesEveryBlockedProducer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-close) | close/abort가 막힌 생산자를 모두 깨움 | 80 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`WakesEveryBlockedProducer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-abort) | close/abort가 막힌 생산자를 모두 깨움 | 81 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`WakesEveryBlockedConsumer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-close) | close/abort가 막힌 소비자를 모두 깨움 | 81 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`WakesEveryBlockedConsumer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-abort) | close/abort가 막힌 소비자를 모두 깨움 | 81 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`WakesTimedConsumer/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-close) | close/abort가 시한부 소비자를 깨움 | 20 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`WakesTimedConsumer/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-abort) | close/abort가 시한부 소비자를 깨움 | 20 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BlockedProducerUnblockedByConsumerThenShutdown/Close`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-close) | 소비로 풀린 생산자 후 종료 | 20 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BlockedProducerUnblockedByConsumerThenShutdown/Abort`](#t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-abort) | 소비로 풀린 생산자 후 종료 | 20 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-close"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedProducer/Close` — close/abort가 막힌 생산자를 모두 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (80 ms) · ASan+UBSan ✅ PASS (83 ms) · Clang TSan ✅ PASS (83 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 가득 찬 용량 1 큐에 push 중인 4개 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 모든 push가 false로 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedproducer-abort"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedProducer/Abort` — close/abort가 막힌 생산자를 모두 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (81 ms) · ASan+UBSan ✅ PASS (84 ms) · Clang TSan ✅ PASS (84 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 가득 찬 용량 1 큐에 push 중인 4개 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 모든 push가 false로 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-close"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedConsumer/Close` — close/abort가 막힌 소비자를 모두 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (81 ms) · ASan+UBSan ✅ PASS (84 ms) · Clang TSan ✅ PASS (85 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 빈 큐에서 pop 중인 4개 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 모든 pop이 nullopt로 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakeseveryblockedconsumer-abort"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.WakesEveryBlockedConsumer/Abort` — close/abort가 막힌 소비자를 모두 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (81 ms) · ASan+UBSan ✅ PASS (84 ms) · Clang TSan ✅ PASS (84 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 빈 큐에서 pop 중인 4개 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 모든 pop이 nullopt로 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-close"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.WakesTimedConsumer/Close` — close/abort가 시한부 소비자를 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (20 ms) · ASan+UBSan ✅ PASS (20 ms) · Clang TSan ✅ PASS (21 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 1시간 pop_until 대기 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 nullopt 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-wakestimedconsumer-abort"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.WakesTimedConsumer/Abort` — close/abort가 시한부 소비자를 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (20 ms) · ASan+UBSan ✅ PASS (20 ms) · Clang TSan ✅ PASS (20 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 1시간 pop_until 대기 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 nullopt 반환 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-close"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.BlockedProducerUnblockedByConsumerThenShutdown/Close` — 소비로 풀린 생산자 후 종료

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (20 ms) · ASan+UBSan ✅ PASS (20 ms) · Clang TSan ✅ PASS (21 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 가득 찬 큐에 막힌 생산자 |
| **When** | pop으로 공간 확보 후 close 또는 abort |
| **Then** | 생산자 push 성공, close는 남은 원소 반환·abort는 폐기 |
| 바이너리 | `sv_unit_bounded_queue` |

<a id="t-sv-unit-bounded-queue-closeandabort-boundedqueueshutdown-blockedproducerunblockedbyconsumerthenshutdown-abort"></a>

##### ✅ `CloseAndAbort/BoundedQueueShutdown.BlockedProducerUnblockedByConsumerThenShutdown/Abort` — 소비로 풀린 생산자 후 종료

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (20 ms) · ASan+UBSan ✅ PASS (20 ms) · Clang TSan ✅ PASS (21 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 가득 찬 큐에 막힌 생산자 |
| **When** | pop으로 공간 확보 후 close 또는 abort |
| **Then** | 생산자 push 성공, close는 남은 원소 반환·abort는 폐기 |
| 바이너리 | `sv_unit_bounded_queue` |

### `sv_unit_buffer_pool`

#### 스위트 `BufferPool` — 8/8 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CapacityAndSlotSize`](#t-sv-unit-buffer-pool-bufferpool-capacityandslotsize) | BufferPool 용량과 슬롯 크기 | 0 | REQ-3.1, REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`TryAcquireFailsImmediatelyWhenExhausted`](#t-sv-unit-buffer-pool-bufferpool-tryacquirefailsimmediatelywhenexhausted) | 풀 고갈 시 try_acquire 즉시 실패 | 0 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MoveTransfersOwnershipWithoutReturning`](#t-sv-unit-buffer-pool-bufferpool-movetransfersownershipwithoutreturning) | 이동은 소유권만 이전 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MoveAssignOverHeldLeaseReturnsTheOldSlot`](#t-sv-unit-buffer-pool-bufferpool-moveassignoverheldleasereturnstheoldslot) | 보유 lease 위 이동 대입은 기존 슬롯 반환 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`LeasesOutliveThePoolWithoutUseAfterFree`](#t-sv-unit-buffer-pool-bufferpool-leasesoutlivethepoolwithoutuseafterfree) | 풀보다 오래 사는 lease의 UAF 없음 | 0 | REQ-3.6 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AllSlotsReturnAndAreReusable`](#t-sv-unit-buffer-pool-bufferpool-allslotsreturnandarereusable) | 모든 슬롯 반환 및 재사용 | 0 | REQ-3.6 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ConcurrentAcquireReleaseKeepsCount`](#t-sv-unit-buffer-pool-bufferpool-concurrentacquirereleasekeepscount) | 동시 획득·반환 후 계수 보존 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`LeaseReleasedOnAnotherThreadAfterPoolDestroyed`](#t-sv-unit-buffer-pool-bufferpool-leasereleasedonanotherthreadafterpooldestroyed) | 풀 파괴 후 다른 스레드의 lease 반환 | 0 | REQ-3.6 | INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-buffer-pool-bufferpool-capacityandslotsize"></a>

##### ✅ `BufferPool.CapacityAndSlotSize` — BufferPool 용량과 슬롯 크기

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | — |
| **Given** | 슬롯 3개×128B BufferPool |
| **When** | try_acquire() 1회 |
| **Then** | 용량 3, 슬롯 128B, 가용 3→2 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-tryacquirefailsimmediatelywhenexhausted"></a>

##### ✅ `BufferPool.TryAcquireFailsImmediatelyWhenExhausted` — 풀 고갈 시 try_acquire 즉시 실패

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 슬롯 2개를 모두 점유한 BufferPool |
| **When** | try_acquire() 5회 후 슬롯 1개 반환·재획득 |
| **Then** | 고갈 중에는 블로킹 없이 null, 반환 후 다시 획득 가능 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-movetransfersownershipwithoutreturning"></a>

##### ✅ `BufferPool.MoveTransfersOwnershipWithoutReturning` — 이동은 소유권만 이전

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 슬롯 2개 BufferPool의 lease 1개 |
| **When** | 이동 생성·이동 대입·moved-from reset |
| **Then** | 이동 중에는 슬롯이 반환되지 않고 최종 reset에서만 반환 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-moveassignoverheldleasereturnstheoldslot"></a>

##### ✅ `BufferPool.MoveAssignOverHeldLeaseReturnsTheOldSlot` — 보유 lease 위 이동 대입은 기존 슬롯 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 두 슬롯을 모두 보유 |
| **When** | a = std::move(b) |
| **Then** | a의 이전 슬롯이 즉시 풀로 반환 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-leasesoutlivethepoolwithoutuseafterfree"></a>

##### ✅ `BufferPool.LeasesOutliveThePoolWithoutUseAfterFree` — 풀보다 오래 사는 lease의 UAF 없음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-7 |
| **Given** | lease 2개를 쥔 채 BufferPool 객체 파괴 |
| **When** | lease 읽기·쓰기·이동·반환 |
| **Then** | ASan 오류 없이 데이터가 보존되고 반환도 안전 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-allslotsreturnandarereusable"></a>

##### ✅ `BufferPool.AllSlotsReturnAndAreReusable` — 모든 슬롯 반환 및 재사용

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-7 |
| **Given** | 슬롯 8개 BufferPool |
| **When** | 3라운드 동안 전 슬롯 획득 후 일괄 해제 |
| **Then** | 매 라운드 서로 다른 8개 슬롯을 얻고 해제 후 가용 수가 용량으로 복구 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-concurrentacquirereleasekeepscount"></a>

##### ✅ `BufferPool.ConcurrentAcquireReleaseKeepsCount` — 동시 획득·반환 후 계수 보존

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (13 ms) · Clang TSan ✅ PASS (53 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 슬롯 4개 BufferPool과 6개 스레드 |
| **When** | 스레드당 2,000회 try_acquire·해제 |
| **Then** | 종료 후 가용 수가 용량과 같고 TSan 경고 없음 |
| 바이너리 | `sv_unit_buffer_pool` |

<a id="t-sv-unit-buffer-pool-bufferpool-leasereleasedonanotherthreadafterpooldestroyed"></a>

##### ✅ `BufferPool.LeaseReleasedOnAnotherThreadAfterPoolDestroyed` — 풀 파괴 후 다른 스레드의 lease 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-7 |
| **Given** | lease를 소비자 스레드로 이동 |
| **When** | 풀 파괴 후 소비자가 쓰기·반환 |
| **Then** | UAF·데이터 경합 없이 종료 |
| 바이너리 | `sv_unit_buffer_pool` |

### `sv_unit_encode_fanout`

#### 스위트 `CloseAndAbort/FanoutShutdown` — 4/4 PASS · 161 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`WakesEveryBlockedConsumer/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-close) | close/abort가 막힌 인코더 소비자를 깨움 | 80 | REQ-3.3, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`WakesEveryBlockedConsumer/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-abort) | close/abort가 막힌 인코더 소비자를 깨움 | 81 | REQ-3.3, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ShutdownIsIdempotent/Close`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-close) | fanout 종료 멱등성 | 0 | REQ-3.3 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ShutdownIsIdempotent/Abort`](#t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-abort) | fanout 종료 멱등성 | 0 | REQ-3.3 | INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-close"></a>

##### ✅ `CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Close` — close/abort가 막힌 인코더 소비자를 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (80 ms) · ASan+UBSan ✅ PASS (82 ms) · Clang TSan ✅ PASS (83 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 빈 링에서 pop 중인 4채널 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 모두 빈 결과로 반환 |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-wakeseveryblockedconsumer-abort"></a>

##### ✅ `CloseAndAbort/FanoutShutdown.WakesEveryBlockedConsumer/Abort` — close/abort가 막힌 인코더 소비자를 깨움

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (81 ms) · ASan+UBSan ✅ PASS (84 ms) · Clang TSan ✅ PASS (84 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 빈 링에서 pop 중인 4채널 스레드 |
| **When** | close 또는 abort |
| **Then** | 10초 가드 내 모두 빈 결과로 반환 |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-close"></a>

##### ✅ `CloseAndAbort/FanoutShutdown.ShutdownIsIdempotent/Close` — fanout 종료 멱등성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-6 |
| **Given** | 2채널 fanout |
| **When** | close/abort 반복 호출 |
| **Then** | pop은 nullopt |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-closeandabort-fanoutshutdown-shutdownisidempotent-abort"></a>

##### ✅ `CloseAndAbort/FanoutShutdown.ShutdownIsIdempotent/Abort` — fanout 종료 멱등성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-6 |
| **Given** | 2채널 fanout |
| **When** | close/abort 반복 호출 |
| **Then** | pop은 nullopt |
| 바이너리 | `sv_unit_encode_fanout` |

#### 스위트 `EncodeFanout` — 4/4 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`AdmitsWholeSetAndKeepsPerChannelFifo`](#t-sv-unit-encode-fanout-encodefanout-admitswholesetandkeepsperchannelfifo) | 세트 전체 승인과 채널별 FIFO | 0 | REQ-3.3 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`OneSaturatedChannelRejectsWholeSetWithoutTouchingOthers`](#t-sv-unit-encode-fanout-encodefanout-onesaturatedchannelrejectswholesetwithouttouchingothers) | 한 채널 포화 시 세트 전체 거부(All-or-Nothing) | 0 | REQ-3.3 | INV-1, INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`CloseDrainsThenEnds`](#t-sv-unit-encode-fanout-encodefanout-closedrainsthenends) | close는 소진 후 종료 | 0 | REQ-3.3 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AbortDiscardsQueuedJobs`](#t-sv-unit-encode-fanout-encodefanout-abortdiscardsqueuedjobs) | abort는 대기 작업 폐기 | 0 | REQ-3.3 | INV-6, INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-encode-fanout-encodefanout-admitswholesetandkeepsperchannelfifo"></a>

##### ✅ `EncodeFanout.AdmitsWholeSetAndKeepsPerChannelFifo` — 세트 전체 승인과 채널별 FIFO

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1 |
| **Given** | 3채널×용량 4 fanout |
| **When** | 세트 3개 try_push 후 채널별 pop |
| **Then** | 각 채널이 set 0,1,2 순으로 받고 lease 전부 반환 |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-encodefanout-onesaturatedchannelrejectswholesetwithouttouchingothers"></a>

##### ✅ `EncodeFanout.OneSaturatedChannelRejectsWholeSetWithoutTouchingOthers` — 한 채널 포화 시 세트 전체 거부(All-or-Nothing)

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-3 |
| **Given** | 채널 1만 가득 찬 fanout |
| **When** | 새 세트 try_push |
| **Then** | 거부되고 어떤 링도 변하지 않으며 거부된 lease는 풀로 반환 |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-encodefanout-closedrainsthenends"></a>

##### ✅ `EncodeFanout.CloseDrainsThenEnds` — close는 소진 후 종료

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-6 |
| **Given** | 세트 1개가 든 fanout |
| **When** | close() 후 push·pop |
| **Then** | push 거부, 남은 작업 반환 후 nullopt |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-encodefanout-abortdiscardsqueuedjobs"></a>

##### ✅ `EncodeFanout.AbortDiscardsQueuedJobs` — abort는 대기 작업 폐기

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-6, INV-7 |
| **Given** | 세트 2개가 든 fanout |
| **When** | abort() 후 push·pop |
| **Then** | push 거부, 큐 비고 lease 전부 반환 |
| 바이너리 | `sv_unit_encode_fanout` |

#### 스위트 `QueueDepths/FanoutDepth` — 6/6 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`StalledEncoderYieldsDeterministicOverload/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth1) | 정체 인코더의 결정적 overload | 0 | REQ-3.3 | INV-1, INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StalledEncoderYieldsDeterministicOverload/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth3) | 정체 인코더의 결정적 overload | 0 | REQ-3.3 | INV-1, INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StalledEncoderYieldsDeterministicOverload/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth8) | 정체 인코더의 결정적 overload | 0 | REQ-3.3 | INV-1, INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`GateStalledSlowEncoderKeepsChannelsAligned/Depth1`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth1) | 게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지 | 0 | REQ-3.3, REQ-3.6 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`GateStalledSlowEncoderKeepsChannelsAligned/Depth3`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth3) | 게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지 | 0 | REQ-3.3, REQ-3.6 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`GateStalledSlowEncoderKeepsChannelsAligned/Depth8`](#t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth8) | 게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지 | 0 | REQ-3.3, REQ-3.6 | INV-1 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth1"></a>

##### ✅ `QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth1` — 정체 인코더의 결정적 overload

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-3 |
| **Given** | 채널 1 정체, 깊이 1·3·8 fanout |
| **When** | 20틱 try_push(채널 0·2만 소진) |
| **Then** | 정확히 depth개 승인, 나머지 overload, 해제 후 연속 id |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth3"></a>

##### ✅ `QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth3` — 정체 인코더의 결정적 overload

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-3 |
| **Given** | 채널 1 정체, 깊이 1·3·8 fanout |
| **When** | 20틱 try_push(채널 0·2만 소진) |
| **Then** | 정확히 depth개 승인, 나머지 overload, 해제 후 연속 id |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-queuedepths-fanoutdepth-stalledencoderyieldsdeterministicoverload-depth8"></a>

##### ✅ `QueueDepths/FanoutDepth.StalledEncoderYieldsDeterministicOverload/Depth8` — 정체 인코더의 결정적 overload

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-3 |
| **Given** | 채널 1 정체, 깊이 1·3·8 fanout |
| **When** | 20틱 try_push(채널 0·2만 소진) |
| **Then** | 정확히 depth개 승인, 나머지 overload, 해제 후 연속 id |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth1"></a>

##### ✅ `QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth1` — 게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-1 |
| **Given** | 채널 1 SlowEncoder가 게이트에서 정지 |
| **When** | depth+1개 승인·5개 overload 후 게이트 개방 |
| **Then** | 모든 채널 인코더가 동일한 set_id 열을 받음 |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth3"></a>

##### ✅ `QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth3` — 게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-1 |
| **Given** | 채널 1 SlowEncoder가 게이트에서 정지 |
| **When** | depth+1개 승인·5개 overload 후 게이트 개방 |
| **Then** | 모든 채널 인코더가 동일한 set_id 열을 받음 |
| 바이너리 | `sv_unit_encode_fanout` |

<a id="t-sv-unit-encode-fanout-queuedepths-fanoutdepth-gatestalledslowencoderkeepschannelsaligned-depth8"></a>

##### ✅ `QueueDepths/FanoutDepth.GateStalledSlowEncoderKeepsChannelsAligned/Depth8` — 게이트로 멈춘 SlowEncoder에서도 채널 정렬 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-1 |
| **Given** | 채널 1 SlowEncoder가 게이트에서 정지 |
| **When** | depth+1개 승인·5개 overload 후 게이트 개방 |
| **Then** | 모든 채널 인코더가 동일한 set_id 열을 받음 |
| 바이너리 | `sv_unit_encode_fanout` |

### `sv_unit_frame_payload_and_pool_bench`

#### 스위트 `BufferPoolBench` — 1/1 PASS · 10 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`FixedPoolVsPerFrameDynamicAlloc1080pI420`](#t-sv-unit-frame-payload-and-pool-bench-bufferpoolbench-fixedpoolvsperframedynamicalloc1080pi420) | 1080p I420 allocation cost | 10 | REQ-3.1 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-frame-payload-and-pool-bench-bufferpoolbench-fixedpoolvsperframedynamicalloc1080pi420"></a>

##### ✅ `BufferPoolBench.FixedPoolVsPerFrameDynamicAlloc1080pI420` — 1080p I420 allocation cost

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (10 ms) · ASan+UBSan ✅ PASS (332 ms) · Clang TSan ✅ PASS (679 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 120 frames at four channels and 30 fps |
| **When** | Write one byte per page with reuse and fresh vectors |
| **Then** | Reuse incurs fewer minor faults |
| 측정 지표 | `pool_total_ms` = **0.605704** · `dyn_total_ms` = **6.495568** · `pool_p99_us` = **6.133** · `dyn_p99_us` = **945.009** · `pool_minflt` = **0** · `dyn_minflt` = **1519** · `speedup_x` = **10.7239972** |
| 바이너리 | `sv_unit_frame_payload_and_pool_bench` |

#### 스위트 `FramePayload` — 5/5 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`LeaseOrLastHardwareOwner`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-leaseorlasthardwareowner) | Payload ownership | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`QueueDrainAndAbort`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-queuedrainandabort) | Queue lifetime | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FanoutDrainAndAbort`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-fanoutdrainandabort) | Fanout lifetime | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`DmaBufDescriptorLifetime`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-dmabufdescriptorlifetime) | Descriptor ownership | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ChannelBounds`](#t-sv-unit-frame-payload-and-pool-bench-framepayload-channelbounds) | Channel bounds | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-frame-payload-and-pool-bench-framepayload-leaseorlasthardwareowner"></a>

##### ✅ `FramePayload.LeaseOrLastHardwareOwner` — Payload ownership

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | An empty frame |
| **When** | Attach a lease then a shared handle |
| **Then** | Only live payloads count and the last owner releases once |
| 바이너리 | `sv_unit_frame_payload_and_pool_bench` |

<a id="t-sv-unit-frame-payload-and-pool-bench-framepayload-queuedrainandabort"></a>

##### ✅ `FramePayload.QueueDrainAndAbort` — Queue lifetime

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Two owned frames |
| **When** | Pop one and abort |
| **Then** | Only the queued frame is released before the consumer finishes |
| 바이너리 | `sv_unit_frame_payload_and_pool_bench` |

<a id="t-sv-unit-frame-payload-and-pool-bench-framepayload-fanoutdrainandabort"></a>

##### ✅ `FramePayload.FanoutDrainAndAbort` — Fanout lifetime

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Two channel jobs |
| **When** | Consume channel zero and abort |
| **Then** | Each channel releases its own hardware frame exactly once |
| 바이너리 | `sv_unit_frame_payload_and_pool_bench` |

<a id="t-sv-unit-frame-payload-and-pool-bench-framepayload-dmabufdescriptorlifetime"></a>

##### ✅ `FramePayload.DmaBufDescriptorLifetime` — Descriptor ownership

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | A stand-in file descriptor |
| **When** | Move the DMA handle |
| **Then** | The descriptor remains valid until the last owner closes it |
| 바이너리 | `sv_unit_frame_payload_and_pool_bench` |

<a id="t-sv-unit-frame-payload-and-pool-bench-framepayload-channelbounds"></a>

##### ✅ `FramePayload.ChannelBounds` — Channel bounds

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | Default configuration |
| **When** | Validate zero through 17 channels |
| **Then** | Only one through sixteen are accepted |
| 바이너리 | `sv_unit_frame_payload_and_pool_bench` |

### `sv_unit_gmock_interactions`

#### 스위트 `GMockControllerInteraction` — 1/1 PASS · 1.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`RedeliveredStartIsDeduplicatedAndFactoryRunsOnce`](#t-sv-unit-gmock-interactions-gmockcontrollerinteraction-redeliveredstartisdeduplicatedandfactoryrunsonce) | Controller 명령 중복 제거(start(A)→stop(B)→start(A)) | 1.0 | REQ-3.5 | INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-gmock-interactions-gmockcontrollerinteraction-redeliveredstartisdeduplicatedandfactoryrunsonce"></a>

##### ✅ `GMockControllerInteraction.RedeliveredStartIsDeduplicatedAndFactoryRunsOnce` — Controller 명령 중복 제거(start(A)→stop(B)→start(A))

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (4.0 ms) · Clang TSan ✅ PASS (4.0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | INV-7 |
| **Given** | MockFunction 리소스 팩토리와 StrictMock MQTT 클라이언트로 배선한 Controller |
| **When** | MQTT 핸들러로 start(A), stop(B), 재전달 start(A)를 차례로 전달 |
| **Then** | 리소스 팩토리는 정확히 1회 호출되고 재전달된 start(A)는 무시되어 idle 유지, 상태 발행은 starting→running→stopping→idle 4회뿐 |
| 측정 지표 | `factory_calls` = **1** · `published_transitions` = **4** |
| 바이너리 | `sv_unit_gmock_interactions` |

#### 스위트 `GMockSessionInteraction` — 1/1 PASS · 68 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish`](#t-sv-unit-gmock-interactions-gmocksessioninteraction-cleanshutdownordersencodeflushendofstreamthenfinish) | 정상 종료 시 encode→flush→EOS 표지→finish 순서 | 68 | REQ-3.2, REQ-3.3 | INV-5, INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-gmock-interactions-gmocksessioninteraction-cleanshutdownordersencodeflushendofstreamthenfinish"></a>

##### ✅ `GMockSessionInteraction.CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish` — 정상 종료 시 encode→flush→EOS 표지→finish 순서

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (68 ms) · ASan+UBSan ✅ PASS (76 ms) · Clang TSan ✅ PASS (76 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-5, INV-6 |
| **Given** | 1채널 Session(max_sets=25), StrictMock 인코더와 StrictMock 세그먼트 싱크 |
| **When** | 틱 한도까지 실행해 정상 drain 후 join |
| **Then** | encode 1회 이상 → flush 1회 → 인코더 EOS SegmentDone 1회 → finish 1회 순서가 지켜지고 abort는 0회, 기록된 AccessUnit 수는 승인 세트 수와 같음 |
| 측정 지표 | `planned_sets` = **25** · `accepted_sets` = **25** |
| 바이너리 | `sv_unit_gmock_interactions` |

#### 스위트 `GMockStatusReporterInteraction` — 1/1 PASS · 1.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`BootReportAbsoluteGridAndFloorSurviveFailures`](#t-sv-unit-gmock-interactions-gmockstatusreporterinteraction-bootreportabsolutegridandfloorsurvivefailures) | StatusReporter H0 + 25s 절대 격자 + 20s 하한 | 1.0 | REQ-3.4, REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-gmock-interactions-gmockstatusreporterinteraction-bootreportabsolutegridandfloorsurvivefailures"></a>

##### ✅ `GMockStatusReporterInteraction.BootReportAbsoluteGridAndFloorSurviveFailures` — StatusReporter H0 + 25s 절대 격자 + 20s 하한

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (2.0 ms) · Clang TSan ✅ PASS (2.0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | — |
| **Given** | 수동 FakeClock과 StrictMock HTTP 클라이언트(false 반환, 예외, 성공 순서) |
| **When** | 부팅 후 25s·25s·35s·40s씩 시간을 전진 |
| **Then** | post가 t0, t0+25s, t0+50s, t0+85s, t0+125s에 정확히 5회 호출되고 status_seq가 단조 증가하며 실패 2회가 http_failures에 누적되어도 다음 격자에서 계속 호출 |
| 측정 지표 | `posts` = **5** · `min_interval_ns` = **25000000000** |
| 바이너리 | `sv_unit_gmock_interactions` |

#### 스위트 `Stages/GMockSessionFailure` — 2/2 PASS · 12 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`FailureAbortsSinkAndNeverFinishes/EncoderThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-encoderthrows) | 장애 시 finish() 금지·abort() 호출 | 4.0 | REQ-3.2, REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailureAbortsSinkAndNeverFinishes/SourceThrows`](#t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-sourcethrows) | 장애 시 finish() 금지·abort() 호출 | 8.0 | REQ-3.2, REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-encoderthrows"></a>

##### ✅ `Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/EncoderThrows` — 장애 시 finish() 금지·abort() 호출

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (5.0 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 1채널 Session과 StrictMock 싱크, 인코더 또는 영상 소스에 예외 주입 |
| **When** | 세션 실행 중 주입된 예외 발생 후 join |
| **Then** | finish()는 0회, abort()는 정확히 1회이며 abort 이후 write 없음, join()은 주입된 예외를 재전파 |
| 바이너리 | `sv_unit_gmock_interactions` |

<a id="t-sv-unit-gmock-interactions-stages-gmocksessionfailure-failureabortssinkandneverfinishes-sourcethrows"></a>

##### ✅ `Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/SourceThrows` — 장애 시 finish() 금지·abort() 호출

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (8.0 ms) · ASan+UBSan ✅ PASS (9.0 ms) · Clang TSan ✅ PASS (10 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 1채널 Session과 StrictMock 싱크, 인코더 또는 영상 소스에 예외 주입 |
| **When** | 세션 실행 중 주입된 예외 발생 후 join |
| **Then** | finish()는 0회, abort()는 정확히 1회이며 abort 이후 write 없음, join()은 주입된 예외를 재전파 |
| 바이너리 | `sv_unit_gmock_interactions` |

### `sv_unit_lsp_contracts`

#### 스위트 `SensorSourceContract/CsvSensorSource` — 2/2 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ValidSamplesAreFiniteAndTimeIsMonotone`](#t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-validsamplesarefiniteandtimeismonotone) | 센서 표본의 유한 수치와 단조 증가 시각 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-endofstreamisstickyorrepeatedreadsstaystable) | 센서 정상 Eof 또는 반복 읽기 안정성 | 0 | REQ-3.1, REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-validsamplesarefiniteandtimeismonotone"></a>

##### ✅ `SensorSourceContract/CsvSensorSource.ValidSamplesAreFiniteAndTimeIsMonotone` — 센서 표본의 유한 수치와 단조 증가 시각

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | ISensorSource 구현체(유한 CSV는 NaN 행 1개 포함) |
| **When** | 100ms 간격 목표 시각으로 최대 50회 read() |
| **Then** | SensorSample의 수치는 모두 유한하고 sample_ns는 음수가 아니며 감소하지 않음; 유한 소스는 유효 행 수만큼만 표본을 낸 뒤 Eof |
| 측정 지표 | `samples_read` = **6** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-sensorsourcecontract-csvsensorsource-endofstreamisstickyorrepeatedreadsstaystable"></a>

##### ✅ `SensorSourceContract/CsvSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable` — 센서 정상 Eof 또는 반복 읽기 안정성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | — |
| **Given** | ISensorSource 구현체 |
| **When** | 유한 소스는 Eof 이후 5회 추가 read(), 무한 소스는 1,000회 연속 read() |
| **Then** | 유한 소스는 Eof가 유지되고, 무한 소스는 SourceError·Eof 없이 유한 표본만 반환 |
| 바이너리 | `sv_unit_lsp_contracts` |

#### 스위트 `SensorSourceContract/FakeSensorSource` — 2/2 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ValidSamplesAreFiniteAndTimeIsMonotone`](#t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-validsamplesarefiniteandtimeismonotone) | 센서 표본의 유한 수치와 단조 증가 시각 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-endofstreamisstickyorrepeatedreadsstaystable) | 센서 정상 Eof 또는 반복 읽기 안정성 | 0 | REQ-3.1, REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-validsamplesarefiniteandtimeismonotone"></a>

##### ✅ `SensorSourceContract/FakeSensorSource.ValidSamplesAreFiniteAndTimeIsMonotone` — 센서 표본의 유한 수치와 단조 증가 시각

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | ISensorSource 구현체(유한 CSV는 NaN 행 1개 포함) |
| **When** | 100ms 간격 목표 시각으로 최대 50회 read() |
| **Then** | SensorSample의 수치는 모두 유한하고 sample_ns는 음수가 아니며 감소하지 않음; 유한 소스는 유효 행 수만큼만 표본을 낸 뒤 Eof |
| 측정 지표 | `samples_read` = **50** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-sensorsourcecontract-fakesensorsource-endofstreamisstickyorrepeatedreadsstaystable"></a>

##### ✅ `SensorSourceContract/FakeSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable` — 센서 정상 Eof 또는 반복 읽기 안정성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | — |
| **Given** | ISensorSource 구현체 |
| **When** | 유한 소스는 Eof 이후 5회 추가 read(), 무한 소스는 1,000회 연속 read() |
| **Then** | 유한 소스는 Eof가 유지되고, 무한 소스는 SourceError·Eof 없이 유한 표본만 반환 |
| 측정 지표 | `stable_reads` = **1000** |
| 바이너리 | `sv_unit_lsp_contracts` |

#### 스위트 `SensorSourceContract/SimulatedSensorSource` — 2/2 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ValidSamplesAreFiniteAndTimeIsMonotone`](#t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-validsamplesarefiniteandtimeismonotone) | 센서 표본의 유한 수치와 단조 증가 시각 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`EndOfStreamIsStickyOrRepeatedReadsStayStable`](#t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-endofstreamisstickyorrepeatedreadsstaystable) | 센서 정상 Eof 또는 반복 읽기 안정성 | 0 | REQ-3.1, REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-validsamplesarefiniteandtimeismonotone"></a>

##### ✅ `SensorSourceContract/SimulatedSensorSource.ValidSamplesAreFiniteAndTimeIsMonotone` — 센서 표본의 유한 수치와 단조 증가 시각

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | ISensorSource 구현체(유한 CSV는 NaN 행 1개 포함) |
| **When** | 100ms 간격 목표 시각으로 최대 50회 read() |
| **Then** | SensorSample의 수치는 모두 유한하고 sample_ns는 음수가 아니며 감소하지 않음; 유한 소스는 유효 행 수만큼만 표본을 낸 뒤 Eof |
| 측정 지표 | `samples_read` = **50** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-sensorsourcecontract-simulatedsensorsource-endofstreamisstickyorrepeatedreadsstaystable"></a>

##### ✅ `SensorSourceContract/SimulatedSensorSource.EndOfStreamIsStickyOrRepeatedReadsStayStable` — 센서 정상 Eof 또는 반복 읽기 안정성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | — |
| **Given** | ISensorSource 구현체 |
| **When** | 유한 소스는 Eof 이후 5회 추가 read(), 무한 소스는 1,000회 연속 read() |
| **Then** | 유한 소스는 Eof가 유지되고, 무한 소스는 SourceError·Eof 없이 유한 표본만 반환 |
| 측정 지표 | `stable_reads` = **1000** |
| 바이너리 | `sv_unit_lsp_contracts` |

#### 스위트 `VideoSourceContract/FakeVideoSource` — 4/4 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`TraitsAreValidAndStable`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-traitsarevalidandstable) | 영상 소스 traits() 유효성 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SuccessfulReadYieldsFullI420FrameForTheRequestedTick`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-successfulreadyieldsfulli420framefortherequestedtick) | read() 성공 시 요청 tick의 완전한 I420 프레임 반환 | 0 | REQ-3.1 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-requeststopisidempotentandreadneverblocks) | request_stop() 이후 안전 종료·무블로킹 | 0 | REQ-3.1, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-poolexhaustionyieldsmissingwithoutblocking) | BufferPool 고갈 시 Missing 반환 | 0 | REQ-3.1, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-traitsarevalidandstable"></a>

##### ✅ `VideoSourceContract/FakeVideoSource.TraitsAreValidAndStable` — 영상 소스 traits() 유효성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 64x48 25fps로 구성한 IVideoSource 구현체 |
| **When** | traits()를 두 번 조회 |
| **Then** | 양수·유한 fps, 정의된 SyncBasis, 양수 해상도이며 두 조회 결과가 동일 |
| 측정 지표 | `fps` = **25** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-successfulreadyieldsfulli420framefortherequestedtick"></a>

##### ✅ `VideoSourceContract/FakeVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick` — read() 성공 시 요청 tick의 완전한 I420 프레임 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | I420 크기(width*height*3/2) 슬롯 4개 BufferPool |
| **When** | tick 0~3을 차례로 read() |
| **Then** | PreparedFrame의 lease 크기가 I420 크기와 일치하고 channel·set_id가 요청과 같으며 publish_ns는 비어 있고 프레임 해제 시 슬롯이 풀로 반환 |
| 측정 지표 | `i420_bytes` = **4608** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-requeststopisidempotentandreadneverblocks"></a>

##### ✅ `VideoSourceContract/FakeVideoSource.RequestStopIsIdempotentAndReadNeverBlocks` — request_stop() 이후 안전 종료·무블로킹

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 정상 동작 중인 IVideoSource와 공유 StopState |
| **When** | request_stop()을 두 번 호출하고 StopState를 취소한 뒤 별도 스레드에서 read() |
| **Then** | read()가 10초 가드 안에 반환하고 어떤 결과든 풀 슬롯을 누수하지 않으며 소멸도 안전 |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-fakevideosource-poolexhaustionyieldsmissingwithoutblocking"></a>

##### ✅ `VideoSourceContract/FakeVideoSource.PoolExhaustionYieldsMissingWithoutBlocking` — BufferPool 고갈 시 Missing 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 슬롯 1개 BufferPool의 유일한 슬롯을 테스트가 점유 |
| **When** | 별도 스레드에서 read() 후 슬롯을 반환하고 다음 tick을 read() |
| **Then** | 고갈 중에는 크래시·블로킹 없이 Missing, 반환 후에는 PreparedFrame |
| 바이너리 | `sv_unit_lsp_contracts` |

#### 스위트 `VideoSourceContract/SyntheticVideoSource` — 4/4 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`TraitsAreValidAndStable`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-traitsarevalidandstable) | 영상 소스 traits() 유효성 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SuccessfulReadYieldsFullI420FrameForTheRequestedTick`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-successfulreadyieldsfulli420framefortherequestedtick) | read() 성공 시 요청 tick의 완전한 I420 프레임 반환 | 0 | REQ-3.1 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`RequestStopIsIdempotentAndReadNeverBlocks`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-requeststopisidempotentandreadneverblocks) | request_stop() 이후 안전 종료·무블로킹 | 0 | REQ-3.1, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PoolExhaustionYieldsMissingWithoutBlocking`](#t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-poolexhaustionyieldsmissingwithoutblocking) | BufferPool 고갈 시 Missing 반환 | 0 | REQ-3.1, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-traitsarevalidandstable"></a>

##### ✅ `VideoSourceContract/SyntheticVideoSource.TraitsAreValidAndStable` — 영상 소스 traits() 유효성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 64x48 25fps로 구성한 IVideoSource 구현체 |
| **When** | traits()를 두 번 조회 |
| **Then** | 양수·유한 fps, 정의된 SyncBasis, 양수 해상도이며 두 조회 결과가 동일 |
| 측정 지표 | `fps` = **25** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-successfulreadyieldsfulli420framefortherequestedtick"></a>

##### ✅ `VideoSourceContract/SyntheticVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick` — read() 성공 시 요청 tick의 완전한 I420 프레임 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-1 |
| **Given** | I420 크기(width*height*3/2) 슬롯 4개 BufferPool |
| **When** | tick 0~3을 차례로 read() |
| **Then** | PreparedFrame의 lease 크기가 I420 크기와 일치하고 channel·set_id가 요청과 같으며 publish_ns는 비어 있고 프레임 해제 시 슬롯이 풀로 반환 |
| 측정 지표 | `i420_bytes` = **4608** |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-requeststopisidempotentandreadneverblocks"></a>

##### ✅ `VideoSourceContract/SyntheticVideoSource.RequestStopIsIdempotentAndReadNeverBlocks` — request_stop() 이후 안전 종료·무블로킹

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 정상 동작 중인 IVideoSource와 공유 StopState |
| **When** | request_stop()을 두 번 호출하고 StopState를 취소한 뒤 별도 스레드에서 read() |
| **Then** | read()가 10초 가드 안에 반환하고 어떤 결과든 풀 슬롯을 누수하지 않으며 소멸도 안전 |
| 바이너리 | `sv_unit_lsp_contracts` |

<a id="t-sv-unit-lsp-contracts-videosourcecontract-syntheticvideosource-poolexhaustionyieldsmissingwithoutblocking"></a>

##### ✅ `VideoSourceContract/SyntheticVideoSource.PoolExhaustionYieldsMissingWithoutBlocking` — BufferPool 고갈 시 Missing 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 슬롯 1개 BufferPool의 유일한 슬롯을 테스트가 점유 |
| **When** | 별도 스레드에서 read() 후 슬롯을 반환하고 다음 tick을 read() |
| **Then** | 고갈 중에는 크래시·블로킹 없이 Missing, 반환 후에는 PreparedFrame |
| 바이너리 | `sv_unit_lsp_contracts` |

### `sv_unit_recording_policy`

#### 스위트 `EncodeFanout` — 1/1 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`PartialAdmissionIsAtomicAcrossSelectedChannels`](#t-sv-unit-recording-policy-encodefanout-partialadmissionisatomicacrossselectedchannels) | Sparse channel admission | 0 | REQ-3.3 | INV-1, INV-3 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-recording-policy-encodefanout-partialadmissionisatomicacrossselectedchannels"></a>

##### ✅ `EncodeFanout.PartialAdmissionIsAtomicAcrossSelectedChannels` — Sparse channel admission

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-3 |
| **Given** | Three encoder queues with one full |
| **When** | Admit a subset in both queue modes |
| **Then** | Full selected channels reject the whole batch and skipped channels are untouched |
| 바이너리 | `sv_unit_recording_policy` |

#### 스위트 `FrameSetAssembler` — 2/2 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`HardwareUsesCommonTimestampsOrFallsBackForWholeSet`](#t-sv-unit-recording-policy-framesetassembler-hardwareusescommontimestampsorfallsbackforwholeset) | Hardware offset and fallback | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PreserveExcludesLateAndMissingChannelsAndChecksSurvivors`](#t-sv-unit-recording-policy-framesetassembler-preserveexcludeslateandmissingchannelsandcheckssurvivors) | Partial sets use only timely frames | 0 | REQ-3.2 | INV-3, INV-4 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-recording-policy-framesetassembler-hardwareusescommontimestampsorfallsbackforwholeset"></a>

##### ✅ `FrameSetAssembler.HardwareUsesCommonTimestampsOrFallsBackForWholeSet` — Hardware offset and fallback

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | Two frames with independent publication and hardware times |
| **When** | Vary basis, hardware spread and presence |
| **Then** | Only a complete hardware clock overrides host spread |
| 바이너리 | `sv_unit_recording_policy` |

<a id="t-sv-unit-recording-policy-framesetassembler-preserveexcludeslateandmissingchannelsandcheckssurvivors"></a>

##### ✅ `FrameSetAssembler.PreserveExcludesLateAndMissingChannelsAndChecksSurvivors` — Partial sets use only timely frames

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3, INV-4 |
| **Given** | A late frame, a timeout and two hardware timestamps |
| **When** | Compare strict and preserve decisions |
| **Then** | Only valid channels reach encoding within the offset bound |
| 바이너리 | `sv_unit_recording_policy` |

#### 스위트 `RecordingPolicy` — 2/2 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CudaRequiresDirectDecodeAndNvenc`](#t-sv-unit-recording-policy-recordingpolicy-cudarequiresdirectdecodeandnvenc) | Reject incompatible CUDA frames | 0 | REQ-3.1 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SessionUsesHardwareClockAndOnlyAllocatesNeededPools`](#t-sv-unit-recording-policy-recordingpolicy-sessionuseshardwareclockandonlyallocatesneededpools) | Source traits drive the recording session | 0 | REQ-3.1, REQ-3.2 | INV-4, INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-recording-policy-recordingpolicy-cudarequiresdirectdecodeandnvenc"></a>

##### ✅ `RecordingPolicy.CudaRequiresDirectDecodeAndNvenc` — Reject incompatible CUDA frames

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | INV-7 |
| **Given** | A CUDA file source |
| **When** | Validate codec and preload combinations |
| **Then** | Only direct decoding into an NVENC encoder is supported |
| 바이너리 | `sv_unit_recording_policy` |

<a id="t-sv-unit-recording-policy-recordingpolicy-sessionuseshardwareclockandonlyallocatesneededpools"></a>

##### ✅ `RecordingPolicy.SessionUsesHardwareClockAndOnlyAllocatesNeededPools` — Source traits drive the recording session

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.1, REQ-3.2 |
| 불변식 | INV-4, INV-7 |
| **Given** | Two synchronized host publications with hardware timestamps 3 ms apart |
| **When** | Start one tick with a source-owned pool and a normal source |
| **Then** | Hardware offset rejects the tick and only the normal channel gets a full pool |
| 바이너리 | `sv_unit_recording_policy` |

### `sv_unit_segment_writer_and_sensors`

#### 스위트 `Boundaries/SegmentWriterFailure` — 4/4 PASS · 114 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`BoundaryFailureLeavesEarlierSegmentUntouched/write`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-write) | 경계 장애 시 이전 구간 불변 | 24 | REQ-3.3, REQ-3.6 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BoundaryFailureLeavesEarlierSegmentUntouched/flush`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-flush) | 경계 장애 시 이전 구간 불변 | 25 | REQ-3.3, REQ-3.6 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BoundaryFailureLeavesEarlierSegmentUntouched/close`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-close) | 경계 장애 시 이전 구간 불변 | 25 | REQ-3.3, REQ-3.6 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BoundaryFailureLeavesEarlierSegmentUntouched/rename`](#t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-rename) | 경계 장애 시 이전 구간 불변 | 40 | REQ-3.3, REQ-3.6 | INV-5 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-write"></a>

##### ✅ `Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/write` — 경계 장애 시 이전 구간 불변

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (24 ms) · ASan+UBSan ✅ PASS (26 ms) · Clang TSan ✅ PASS (26 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-5 |
| **Given** | 구간 0 확정 후 write/flush/close/rename 지점 장애 주입 |
| **When** | 구간 1 기록·표지·finish 후 abort |
| **Then** | 구간 0 바이트 동일, commit 1회 유지, 구간 1은 .part로만 남음 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-flush"></a>

##### ✅ `Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/flush` — 경계 장애 시 이전 구간 불변

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (25 ms) · ASan+UBSan ✅ PASS (26 ms) · Clang TSan ✅ PASS (28 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-5 |
| **Given** | 구간 0 확정 후 write/flush/close/rename 지점 장애 주입 |
| **When** | 구간 1 기록·표지·finish 후 abort |
| **Then** | 구간 0 바이트 동일, commit 1회 유지, 구간 1은 .part로만 남음 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-close"></a>

##### ✅ `Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/close` — 경계 장애 시 이전 구간 불변

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (25 ms) · ASan+UBSan ✅ PASS (24 ms) · Clang TSan ✅ PASS (26 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-5 |
| **Given** | 구간 0 확정 후 write/flush/close/rename 지점 장애 주입 |
| **When** | 구간 1 기록·표지·finish 후 abort |
| **Then** | 구간 0 바이트 동일, commit 1회 유지, 구간 1은 .part로만 남음 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-boundaries-segmentwriterfailure-boundaryfailureleavesearliersegmentuntouched-rename"></a>

##### ✅ `Boundaries/SegmentWriterFailure.BoundaryFailureLeavesEarlierSegmentUntouched/rename` — 경계 장애 시 이전 구간 불변

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (40 ms) · ASan+UBSan ✅ PASS (42 ms) · Clang TSan ✅ PASS (43 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-5 |
| **Given** | 구간 0 확정 후 write/flush/close/rename 지점 장애 주입 |
| **When** | 구간 1 기록·표지·finish 후 abort |
| **Then** | 구간 0 바이트 동일, commit 1회 유지, 구간 1은 .part로만 남음 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

#### 스위트 `CsvSensorSource` — 4/4 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`SkipsMalformedRowAndKeepsNextValidValue`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-skipsmalformedrowandkeepsnextvalidvalue) | CSV 잘못된 행 건너뜀 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`RejectsShortRowsAndTimeGoingBackwards`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-rejectsshortrowsandtimegoingbackwards) | 짧은 행·시간 역행 거부 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AcceptsFourMeasurementColumns`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-acceptsfourmeasurementcolumns) | 4열 측정 스키마 허용 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MissingFileIsReportedNotSilentlyEmpty`](#t-sv-unit-segment-writer-and-sensors-csvsensorsource-missingfileisreportednotsilentlyempty) | 없는 CSV 파일 보고 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-segment-writer-and-sensors-csvsensorsource-skipsmalformedrowandkeepsnextvalidvalue"></a>

##### ✅ `CsvSensorSource.SkipsMalformedRowAndKeepsNextValidValue` — CSV 잘못된 행 건너뜀

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 숫자가 아닌 온도 행이 섞인 6열 CSV |
| **When** | 연속 read() |
| **Then** | 잘못된 행은 줄 번호 진단과 함께 건너뛰고 다음 유효 값과 valid=0 행을 반환한 뒤 Eof |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-csvsensorsource-rejectsshortrowsandtimegoingbackwards"></a>

##### ✅ `CsvSensorSource.RejectsShortRowsAndTimeGoingBackwards` — 짧은 행·시간 역행 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 열 부족 행과 timestamp 역행 행이 있는 CSV |
| **When** | 연속 read() |
| **Then** | 두 행을 오류로 건너뛰고 오류 수 2, 마지막 진단은 5행 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-csvsensorsource-acceptsfourmeasurementcolumns"></a>

##### ✅ `CsvSensorSource.AcceptsFourMeasurementColumns` — 4열 측정 스키마 허용

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | sample_ns부터 시작하는 4열 CSV |
| **When** | 연속 read() |
| **Then** | 두 표본 반환 후 Eof, 오류 0 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-csvsensorsource-missingfileisreportednotsilentlyempty"></a>

##### ✅ `CsvSensorSource.MissingFileIsReportedNotSilentlyEmpty` — 없는 CSV 파일 보고

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 존재하지 않는 경로 |
| **When** | CsvSensorSource 생성·read() |
| **Then** | 예외 또는 SourceError로 보고 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

#### 스위트 `SegmentWriterIncomplete` — 1/1 PASS · 2.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CountsPartDirectoriesOnly`](#t-sv-unit-segment-writer-and-sensors-segmentwriterincomplete-countspartdirectoriesonly) | .part 디렉터리만 미완료로 계수 | 2.0 | REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwriterincomplete-countspartdirectoriesonly"></a>

##### ✅ `SegmentWriterIncomplete.CountsPartDirectoriesOnly` — .part 디렉터리만 미완료로 계수

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (2.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | run_a·run_b에 확정 1개와 .part 2개 |
| **When** | count_incomplete |
| **Then** | 2 반환 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

#### 스위트 `SegmentWriterTest` — 12/12 PASS · 264 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`WatermarksCommitSegmentAtomically`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-watermarkscommitsegmentatomically) | 모든 생산자 표지 후 원자적 구간 확정 | 26 | REQ-3.3 | INV-1, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`CommitCallbackSeesFinalManifestAndClosedFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-commitcallbackseesfinalmanifestandclosedfiles) | 확정 콜백에서 최종 파일 확인 | 23 | REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`UnreadablePartDirectoryBlocksSyncAndPublication`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-unreadablepartdirectoryblockssyncandpublication) | 임시 디렉터리 동기화 실패 | 22 | REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StrictStillRequiresEveryTrackForAcceptedTicks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-strictstillrequireseverytrackforacceptedticks) | 기본 정책의 부분 세트 거부 | 4.0 | REQ-3.3 | INV-1, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PreserveCountsPartialSetsOnceAndIndexesOnlyAvailableTracks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preservecountspartialsetsonceandindexesonlyavailabletracks) | 부분 세트의 채널별 기록 | 23 | REQ-3.3 | INV-1, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PreserveRejectsEncodedMissingChannel`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsencodedmissingchannel) | 누락 채널의 영상 거부 | 4.0 | REQ-3.3 | INV-1, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PreserveRejectsSwappedTicksWithEqualTrackCounts`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsswappedtickswithequaltrackcounts) | 채널별 틱 불일치 거부 | 4.0 | REQ-3.3 | INV-1, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FinishCommitsShortLastSegment`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishcommitsshortlastsegment) | finish가 짧은 마지막 구간 확정 | 45 | REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FinishIsTheFinalBarrierWithoutWatermarks`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishisthefinalbarrierwithoutwatermarks) | 표지 없이도 finish가 최종 장벽 | 25 | REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`EmptyVideoSegmentHasNoChannelFiles`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-emptyvideosegmenthasnochannelfiles) | 영상 없는 구간은 채널 파일 생략 | 59 | REQ-3.3 | INV-2, INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AbortNeverPublishesOpenSegment`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-abortneverpublishesopensegment) | abort는 열린 구간을 공개하지 않음 | 25 | REQ-3.3 | INV-5 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`TickListMismatchBlocksRename`](#t-sv-unit-segment-writer-and-sensors-segmentwritertest-ticklistmismatchblocksrename) | 채널 tick 목록 불일치 시 rename 차단 | 4.0 | REQ-3.3 | INV-1, INV-5 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-watermarkscommitsegmentatomically"></a>

##### ✅ `SegmentWriterTest.WatermarksCommitSegmentAtomically` — 모든 생산자 표지 후 원자적 구간 확정

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (26 ms) · ASan+UBSan ✅ PASS (30 ms) · Clang TSan ✅ PASS (34 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-5 |
| **Given** | 2채널 10틱 구간 0 이벤트 |
| **When** | assembler·encoder·sensor SegmentDone 전달 |
| **Then** | 표지 전에는 미공개, 이후 .part 없는 segment_000과 바이트 범위·manifest 일치 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-commitcallbackseesfinalmanifestandclosedfiles"></a>

##### ✅ `SegmentWriterTest.CommitCallbackSeesFinalManifestAndClosedFiles` — 확정 콜백에서 최종 파일 확인

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (23 ms) · ASan+UBSan ✅ PASS (29 ms) · Clang TSan ✅ PASS (25 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 두 채널 영상과 센서 표본 |
| **When** | finish 호출 |
| **Then** | 콜백에서 완성된 파일과 크기 확인 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-unreadablepartdirectoryblockssyncandpublication"></a>

##### ✅ `SegmentWriterTest.UnreadablePartDirectoryBlocksSyncAndPublication` — 임시 디렉터리 동기화 실패

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (22 ms) · ASan+UBSan ✅ PASS (22 ms) · Clang TSan ✅ PASS (23 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 임시 디렉터리 읽기 권한 제거 |
| **When** | finish 호출 |
| **Then** | 공개와 콜백 차단 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-strictstillrequireseverytrackforacceptedticks"></a>

##### ✅ `SegmentWriterTest.StrictStillRequiresEveryTrackForAcceptedTicks` — 기본 정책의 부분 세트 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (9.0 ms) · Clang TSan ✅ PASS (6.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-5 |
| **Given** | 누락 표시한 채널 영상 없음 |
| **When** | finish 호출 |
| **Then** | 확정 차단 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-preservecountspartialsetsonceandindexesonlyavailabletracks"></a>

##### ✅ `SegmentWriterTest.PreserveCountsPartialSetsOnceAndIndexesOnlyAvailableTracks` — 부분 세트의 채널별 기록

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (23 ms) · ASan+UBSan ✅ PASS (26 ms) · Clang TSan ✅ PASS (25 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-5 |
| **Given** | 채널별 누락과 전체 세트 혼합 |
| **When** | 구간 확정 |
| **Then** | 세트별 한 번 집계하고 가용 채널만 기록 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsencodedmissingchannel"></a>

##### ✅ `SegmentWriterTest.PreserveRejectsEncodedMissingChannel` — 누락 채널의 영상 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (4.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-5 |
| **Given** | 누락 표시한 채널도 인코딩 |
| **When** | finish 호출 |
| **Then** | 확정 차단 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-preserverejectsswappedtickswithequaltrackcounts"></a>

##### ✅ `SegmentWriterTest.PreserveRejectsSwappedTicksWithEqualTrackCounts` — 채널별 틱 불일치 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (6.0 ms) · Clang TSan ✅ PASS (4.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-5 |
| **Given** | 두 채널의 틱만 교환 |
| **When** | finish 호출 |
| **Then** | 개수가 같아도 확정 차단 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishcommitsshortlastsegment"></a>

##### ✅ `SegmentWriterTest.FinishCommitsShortLastSegment` — finish가 짧은 마지막 구간 확정

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (45 ms) · ASan+UBSan ✅ PASS (46 ms) · Clang TSan ✅ PASS (47 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 구간 0 확정 후 구간 1에 3틱 |
| **When** | EOS 표지와 finish() |
| **Then** | 구간 1이 3세트로 확정되고 미완료 0 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-finishisthefinalbarrierwithoutwatermarks"></a>

##### ✅ `SegmentWriterTest.FinishIsTheFinalBarrierWithoutWatermarks` — 표지 없이도 finish가 최종 장벽

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (25 ms) · ASan+UBSan ✅ PASS (25 ms) · Clang TSan ✅ PASS (30 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 4틱만 기록 |
| **When** | finish() |
| **Then** | 구간 0이 4세트로 확정 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-emptyvideosegmenthasnochannelfiles"></a>

##### ✅ `SegmentWriterTest.EmptyVideoSegmentHasNoChannelFiles` — 영상 없는 구간은 채널 파일 생략

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (59 ms) · ASan+UBSan ✅ PASS (58 ms) · Clang TSan ✅ PASS (68 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-2, INV-5 |
| **Given** | 구간 1의 10틱 모두 offset 폐기 |
| **When** | 표지·finish로 3개 구간 확정 |
| **Then** | 구간 1은 video_empty이고 채널 파일이 없으며 구간 2는 키프레임 선두 채널 파일로 재개 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-abortneverpublishesopensegment"></a>

##### ✅ `SegmentWriterTest.AbortNeverPublishesOpenSegment` — abort는 열린 구간을 공개하지 않음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (25 ms) · ASan+UBSan ✅ PASS (26 ms) · Clang TSan ✅ PASS (27 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-5 |
| **Given** | 구간 0 확정, 구간 1 기록 중 |
| **When** | abort() |
| **Then** | 구간 1은 .part로 남고 미완료 1 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

<a id="t-sv-unit-segment-writer-and-sensors-segmentwritertest-ticklistmismatchblocksrename"></a>

##### ✅ `SegmentWriterTest.TickListMismatchBlocksRename` — 채널 tick 목록 불일치 시 rename 차단

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (4.0 ms) · Clang TSan ✅ PASS (5.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-5 |
| **Given** | tick 3에서 채널 1 AccessUnit 누락 |
| **When** | 표지·finish |
| **Then** | segment_000이 공개되지 않고 commit 없음 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

#### 스위트 `SimulatedSensorSource` — 1/1 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`FixedSeedIsReproducible`](#t-sv-unit-segment-writer-and-sensors-simulatedsensorsource-fixedseedisreproducible) | 고정 시드 재현성 | 0 | REQ-3.1 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-segment-writer-and-sensors-simulatedsensorsource-fixedseedisreproducible"></a>

##### ✅ `SimulatedSensorSource.FixedSeedIsReproducible` — 고정 시드 재현성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1 |
| 불변식 | — |
| **Given** | 시드 42 두 개와 시드 43 하나 |
| **When** | 50회 read() |
| **Then** | 같은 시드는 동일 값, 다른 시드는 다른 수열, 값은 유한하고 sample_ns는 목표와 같음 |
| 바이너리 | `sv_unit_segment_writer_and_sensors` |

### `sv_unit_session_and_controller`

#### 스위트 `Controller` — 7/7 PASS · 47 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`StartsIdle`](#t-sv-unit-session-and-controller-controller-startsidle) | Controller 초기 상태 idle | 0 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`IdleStartRunningStopIdle`](#t-sv-unit-session-and-controller-controller-idlestartrunningstopidle) | idle→running→idle 전이 | 0 | REQ-3.5 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`NormalEofReturnsToIdleWithoutError`](#t-sv-unit-session-and-controller-controller-normaleofreturnstoidlewithouterror) | 정상 EOF는 오류 없이 idle | 14 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`TickLimitReturnsToIdle`](#t-sv-unit-session-and-controller-controller-ticklimitreturnstoidle) | 틱 한도 도달 시 idle | 23 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`RunningFailureThenRestartThenStop`](#t-sv-unit-session-and-controller-controller-runningfailurethenrestartthenstop) | 실행 중 장애 후 재시작 | 9.0 | REQ-3.5, REQ-3.6 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailedStopGoesIdle`](#t-sv-unit-session-and-controller-controller-failedstopgoesidle) | failed 상태에서 stop은 idle | 0 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StopWhileStartingCancels`](#t-sv-unit-session-and-controller-controller-stopwhilestartingcancels) | starting 중 stop은 취소 | 1.0 | REQ-3.5, REQ-3.6 | INV-6, INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-controller-startsidle"></a>

##### ✅ `Controller.StartsIdle` — Controller 초기 상태 idle

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | 새 Controller |
| **When** | poll |
| **Then** | idle 유지, 팩토리 호출 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controller-idlestartrunningstopidle"></a>

##### ✅ `Controller.IdleStartRunningStopIdle` — idle→running→idle 전이

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | INV-7 |
| **Given** | 새 Controller |
| **When** | start, 중복 start, stop, 중복 stop |
| **Then** | running 중 start·idle 중 stop은 무시, 팩토리 1회, finish 1회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controller-normaleofreturnstoidlewithouterror"></a>

##### ✅ `Controller.NormalEofReturnsToIdleWithoutError` — 정상 EOF는 오류 없이 idle

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (14 ms) · ASan+UBSan ✅ PASS (18 ms) · Clang TSan ✅ PASS (18 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | 5틱에서 EOF인 소스 |
| **When** | start 후 poll |
| **Then** | idle, last_error 없음, finish 1회 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controller-ticklimitreturnstoidle"></a>

##### ✅ `Controller.TickLimitReturnsToIdle` — 틱 한도 도달 시 idle

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (23 ms) · ASan+UBSan ✅ PASS (26 ms) · Clang TSan ✅ PASS (27 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | max_sets=8 |
| **When** | start 후 poll |
| **Then** | idle, SetRecord 8개 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controller-runningfailurethenrestartthenstop"></a>

##### ✅ `Controller.RunningFailureThenRestartThenStop` — 실행 중 장애 후 재시작

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (13 ms) · Clang TSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-7 |
| **Given** | tick 3에 capture 예외 |
| **When** | start→failed, 정상 계획으로 start→stop |
| **Then** | failed와 last_error 보고, 재시작마다 팩토리 새 호출, 최종 idle·누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controller-failedstopgoesidle"></a>

##### ✅ `Controller.FailedStopGoesIdle` — failed 상태에서 stop은 idle

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | 팩토리 예외 |
| **When** | start 후 stop |
| **Then** | failed(last_error 포함) 후 idle |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controller-stopwhilestartingcancels"></a>

##### ✅ `Controller.StopWhileStartingCancels` — starting 중 stop은 취소

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-6, INV-7 |
| **Given** | 팩토리가 게이트에서 대기 |
| **When** | 다른 스레드가 stop 명령 제출 후 게이트 개방 |
| **Then** | idle로 정착, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `ControllerCommands` — 5/5 PASS · 15 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`DuplicateStartAfterStopIsIgnored`](#t-sv-unit-session-and-controller-controllercommands-duplicatestartafterstopisignored) | start(A)→stop(B)→start(A) 재전달 무시 | 1.0 | REQ-3.5 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`OnlyTargetCollectorStartsAndRequiresTargetForStop`](#t-sv-unit-session-and-controller-controllercommands-onlytargetcollectorstartsandrequirestargetforstop) | Collector routing | 1.0 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`DisabledRemoteControlAllowsLocalRecording`](#t-sv-unit-session-and-controller-controllercommands-disabledremotecontrolallowslocalrecording) | Local control | 1.0 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`TargetBootSequenceAbsentMatchingMismatching`](#t-sv-unit-session-and-controller-controllercommands-targetbootsequenceabsentmatchingmismatching) | target_boot_seq 없음·일치·불일치 구분 | 1.0 | REQ-3.5 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SubmitFromManyThreadsIsSafe`](#t-sv-unit-session-and-controller-controllercommands-submitfrommanythreadsissafe) | 다중 스레드 submit 안전 | 11 | REQ-3.5, REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-controllercommands-duplicatestartafterstopisignored"></a>

##### ✅ `ControllerCommands.DuplicateStartAfterStopIsIgnored` — start(A)→stop(B)→start(A) 재전달 무시

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | INV-7 |
| **Given** | 명령 A·B 제출 |
| **When** | 재전달 start(A) 후 poll |
| **Then** | idle 유지, 팩토리 1회 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controllercommands-onlytargetcollectorstartsandrequirestargetforstop"></a>

##### ✅ `ControllerCommands.OnlyTargetCollectorStartsAndRequiresTargetForStop` — Collector routing

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | Two collectors |
| **When** | Submit start and stop |
| **Then** | Only target acts |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controllercommands-disabledremotecontrolallowslocalrecording"></a>

##### ✅ `ControllerCommands.DisabledRemoteControlAllowsLocalRecording` — Local control

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (2.0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | Remote disabled |
| **When** | Submit stop |
| **Then** | Local session continues |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controllercommands-targetbootsequenceabsentmatchingmismatching"></a>

##### ✅ `ControllerCommands.TargetBootSequenceAbsentMatchingMismatching` — target_boot_seq 없음·일치·불일치 구분

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (6.0 ms) |
| 요구사항 | REQ-3.5 |
| 불변식 | — |
| **Given** | boot_seq 7 보드 |
| **When** | boot 8 start, boot 7 start, boot 6 stop, 무지정 stop·start |
| **Then** | 불일치는 거부 결과만 기록, 일치·무지정은 적용, 팩토리 2회 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-controllercommands-submitfrommanythreadsissafe"></a>

##### ✅ `ControllerCommands.SubmitFromManyThreadsIsSafe` — 다중 스레드 submit 안전

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (11 ms) · ASan+UBSan ✅ PASS (51 ms) · Clang TSan ✅ PASS (55 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | — |
| **Given** | 4개 스레드가 start/stop 10회씩 제출 |
| **When** | poll 200회 후 stop |
| **Then** | idle, 누수·TSan 경고 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `ControllerRestart` — 1/1 PASS · 60 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`HundredStartStopCyclesAreClean`](#t-sv-unit-session-and-controller-controllerrestart-hundredstartstopcyclesareclean) | start/stop 100회 무오염 재시작 | 60 | REQ-3.5, REQ-3.6 | INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-controllerrestart-hundredstartstopcyclesareclean"></a>

##### ✅ `ControllerRestart.HundredStartStopCyclesAreClean` — start/stop 100회 무오염 재시작

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (60 ms) · ASan+UBSan ✅ PASS (247 ms) · Clang TSan ✅ PASS (267 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-7 |
| **Given** | Controller와 계수형 가짜 자원 |
| **When** | start→running→stop→idle 100회 |
| **Then** | run_id 100개 고유, 팩토리 100회, 생성 자원 수 정확, 누수 0, 프로세스 식별·카운터 보존 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `Matrix/ControllerFaultMatrix` — 13/13 PASS · 50 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`FailsCleanlyAndRecovers/CaptureInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureinit) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/CaptureRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-capturerun) | 장애 주입 매트릭스 후 정상 복구 | 9.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/CaptureShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureshutdown) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/EncoderInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderinit) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/EncoderRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderrun) | 장애 주입 매트릭스 후 정상 복구 | 9.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/EncoderShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encodershutdown) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/SensorInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorinit) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/SensorRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorrun) | 장애 주입 매트릭스 후 정상 복구 | 11 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/SensorShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorshutdown) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/StorageInit`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageinit) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/StorageRun`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storagerun) | 장애 주입 매트릭스 후 정상 복구 | 4.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/StorageShutdown`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageshutdown) | 장애 주입 매트릭스 후 정상 복구 | 1.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailsCleanlyAndRecovers/ConcurrentCaptureAndEncoder`](#t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-concurrentcaptureandencoder) | 장애 주입 매트릭스 후 정상 복구 | 9.0 | REQ-3.5, REQ-3.6 | INV-5, INV-7 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureinit"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureInit` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-capturerun"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureRun` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (12 ms) · Clang TSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-captureshutdown"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/CaptureShutdown` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (5.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderinit"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderInit` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (2.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encoderrun"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderRun` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (13 ms) · Clang TSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-encodershutdown"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/EncoderShutdown` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (5.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorinit"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorInit` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorrun"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorRun` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (11 ms) · ASan+UBSan ✅ PASS (15 ms) · Clang TSan ✅ PASS (16 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-sensorshutdown"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/SensorShutdown` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (5.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageinit"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageInit` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (3.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storagerun"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageRun` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (7.0 ms) · Clang TSan ✅ PASS (7.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-storageshutdown"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/StorageShutdown` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (6.0 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-matrix-controllerfaultmatrix-failscleanlyandrecovers-concurrentcaptureandencoder"></a>

##### ✅ `Matrix/ControllerFaultMatrix.FailsCleanlyAndRecovers/ConcurrentCaptureAndEncoder` — 장애 주입 매트릭스 후 정상 복구

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (12 ms) · Clang TSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.5, REQ-3.6 |
| 불변식 | INV-5, INV-7 |
| **Given** | (capture·encoder·sensor·storage)×(init·run·shutdown)+동시 장애 |
| **When** | start/stop 후 정상 계획으로 재시작 |
| **Then** | 기대 상태로 정착(오류 메시지 포함), 이후 running→idle 복구, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `Session` — 4/4 PASS · 76 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`RunsToTickLimitAndDrains`](#t-sv-unit-session-and-controller-session-runstoticklimitanddrains) | 틱 한도까지 실행 후 drain | 29 | REQ-3.2, REQ-3.3 | INV-1, INV-3, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`DelayedEncoderOutputIsFlushedOnDrain`](#t-sv-unit-session-and-controller-session-delayedencoderoutputisflushedondrain) | 지연 인코더 출력도 drain에서 flush | 33 | REQ-3.3 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`RequestStopDrainsAndFinalizes`](#t-sv-unit-session-and-controller-session-requeststopdrainsandfinalizes) | request_stop은 drain 후 확정 | 9.0 | REQ-3.2, REQ-3.3 | INV-5, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AbortAllNeverFinalizes`](#t-sv-unit-session-and-controller-session-abortallneverfinalizes) | abort_all은 확정하지 않음 | 5.0 | REQ-3.3, REQ-3.6 | INV-5, INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-session-runstoticklimitanddrains"></a>

##### ✅ `Session.RunsToTickLimitAndDrains` — 틱 한도까지 실행 후 drain

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (29 ms) · ASan+UBSan ✅ PASS (34 ms) · Clang TSan ✅ PASS (35 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-1, INV-3, INV-6 |
| **Given** | 2채널 Session(max_sets=10) |
| **When** | start 후 종료·join |
| **Then** | SetRecord 10개, 채널별 AccessUnit id가 승인 세트와 동일, finish 1회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-session-delayedencoderoutputisflushedondrain"></a>

##### ✅ `Session.DelayedEncoderOutputIsFlushedOnDrain` — 지연 인코더 출력도 drain에서 flush

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (33 ms) · ASan+UBSan ✅ PASS (37 ms) · Clang TSan ✅ PASS (38 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1 |
| **Given** | 3프레임 지연 인코더 2채널 |
| **When** | 12틱 실행 후 join |
| **Then** | 채널별 AccessUnit 수 = 승인 세트 수 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-session-requeststopdrainsandfinalizes"></a>

##### ✅ `Session.RequestStopDrainsAndFinalizes` — request_stop은 drain 후 확정

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (9.0 ms) · ASan+UBSan ✅ PASS (11 ms) · Clang TSan ✅ PASS (11 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-5, INV-6 |
| **Given** | 실행 중 Session |
| **When** | request_stop 2회 후 join |
| **Then** | finish 1회, abort 0회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-session-abortallneverfinalizes"></a>

##### ✅ `Session.AbortAllNeverFinalizes` — abort_all은 확정하지 않음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (5.0 ms) · ASan+UBSan ✅ PASS (8.0 ms) · Clang TSan ✅ PASS (8.0 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-5, INV-6 |
| **Given** | 실행 중 Session |
| **When** | abort_all_noexcept 후 join |
| **Then** | finish 0회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `Stages/SessionFailure` — 4/4 PASS · 26 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`JoinRethrowsStageFailureWithoutFinalizing/Capture`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-capture) | 단계 장애는 join에서 재전파되고 확정 안 됨 | 8.0 | REQ-3.6 | INV-5, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`JoinRethrowsStageFailureWithoutFinalizing/Encoder`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-encoder) | 단계 장애는 join에서 재전파되고 확정 안 됨 | 3.0 | REQ-3.6 | INV-5, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`JoinRethrowsStageFailureWithoutFinalizing/Sensor`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-sensor) | 단계 장애는 join에서 재전파되고 확정 안 됨 | 11 | REQ-3.6 | INV-5, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`JoinRethrowsStageFailureWithoutFinalizing/Storage`](#t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-storage) | 단계 장애는 join에서 재전파되고 확정 안 됨 | 4.0 | REQ-3.6 | INV-5, INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-capture"></a>

##### ✅ `Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Capture` — 단계 장애는 join에서 재전파되고 확정 안 됨

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (8.0 ms) · ASan+UBSan ✅ PASS (10 ms) · Clang TSan ✅ PASS (10 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-5, INV-6 |
| **Given** | capture·encoder·sensor·storage 중 한 단계 예외 |
| **When** | start 후 종료·join |
| **Then** | 주입 메시지가 재전파되고 finish 0회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-encoder"></a>

##### ✅ `Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Encoder` — 단계 장애는 join에서 재전파되고 확정 안 됨

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (3.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (5.0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-5, INV-6 |
| **Given** | capture·encoder·sensor·storage 중 한 단계 예외 |
| **When** | start 후 종료·join |
| **Then** | 주입 메시지가 재전파되고 finish 0회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-sensor"></a>

##### ✅ `Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Sensor` — 단계 장애는 join에서 재전파되고 확정 안 됨

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (11 ms) · ASan+UBSan ✅ PASS (12 ms) · Clang TSan ✅ PASS (13 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-5, INV-6 |
| **Given** | capture·encoder·sensor·storage 중 한 단계 예외 |
| **When** | start 후 종료·join |
| **Then** | 주입 메시지가 재전파되고 finish 0회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-stages-sessionfailure-joinrethrowsstagefailurewithoutfinalizing-storage"></a>

##### ✅ `Stages/SessionFailure.JoinRethrowsStageFailureWithoutFinalizing/Storage` — 단계 장애는 join에서 재전파되고 확정 안 됨

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (6.0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-5, INV-6 |
| **Given** | capture·encoder·sensor·storage 중 한 단계 예외 |
| **When** | start 후 종료·join |
| **Then** | 주입 메시지가 재전파되고 finish 0회, 자원 누수 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `StatusBoard` — 3/3 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`NextReportAssignsMonotoneSequence`](#t-sv-unit-session-and-controller-statusboard-nextreportassignsmonotonesequence) | next_report의 단조 status_seq | 0 | REQ-3.4 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SnapshotIsACopy`](#t-sv-unit-session-and-controller-statusboard-snapshotisacopy) | snapshot은 복사본 | 0 | REQ-3.4, REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`RecordSegmentRetainsLatestFifty`](#t-sv-unit-session-and-controller-statusboard-recordsegmentretainslatestfifty) | saved_files 최근 50건 유지 | 0 | REQ-3.4 | INV-5 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-statusboard-nextreportassignsmonotonesequence"></a>

##### ✅ `StatusBoard.NextReportAssignsMonotoneSequence` — next_report의 단조 status_seq

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | — |
| **Given** | boot_seq 7 StatusBoard |
| **When** | next_report 2회 |
| **Then** | status_seq 증가, generated_at 채움, boot_seq 유지 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-statusboard-snapshotisacopy"></a>

##### ✅ `StatusBoard.SnapshotIsACopy` — snapshot은 복사본

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | — |
| **Given** | StatusBoard |
| **When** | snapshot 수정 후 update |
| **Then** | 보드 원본은 snapshot 수정에 영향받지 않음 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-statusboard-recordsegmentretainslatestfifty"></a>

##### ✅ `StatusBoard.RecordSegmentRetainsLatestFifty` — saved_files 최근 50건 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | INV-5 |
| **Given** | 확정 manifest 60개 |
| **When** | record_segment 60회 |
| **Then** | saved_files 50건(최신 포함·오래된 것 제외), total_files 60, .part 경로 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

#### 스위트 `StatusReporter` — 5/5 PASS · 5.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`BootReportThenAbsoluteGrid`](#t-sv-unit-session-and-controller-statusreporter-bootreportthenabsolutegrid) | 부팅 H0 후 25s 절대 격자 | 1.0 | REQ-3.4 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailuresAreCountedAndScheduleStaysOnGrid`](#t-sv-unit-session-and-controller-statusreporter-failuresarecountedandschedulestaysongrid) | HTTP 실패 계수와 격자 유지 | 1.0 | REQ-3.4, REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ThrowingClientDoesNotStopReporting`](#t-sv-unit-session-and-controller-statusreporter-throwingclientdoesnotstopreporting) | 예외 클라이언트도 보고 지속 | 1.0 | REQ-3.4, REQ-3.6 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BootReportIsSentOnceAcrossSessions`](#t-sv-unit-session-and-controller-statusreporter-bootreportissentonceacrosssessions) | 부팅 보고는 세션과 무관하게 1회 | 1.0 | REQ-3.4 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StopInterruptsWaitAndEndsReporting`](#t-sv-unit-session-and-controller-statusreporter-stopinterruptswaitandendsreporting) | stop이 대기를 깨우고 보고 종료 | 1.0 | REQ-3.4, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-and-controller-statusreporter-bootreportthenabsolutegrid"></a>

##### ✅ `StatusReporter.BootReportThenAbsoluteGrid` — 부팅 H0 후 25s 절대 격자

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | — |
| **Given** | 수동 FakeClock과 가짜 HTTP |
| **When** | 24s·1s·60s 전진 |
| **Then** | t0, t0+25s, t0+85s에 보고, 다음 마감은 20s 하한으로 t0+125s, status_seq 증가 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-statusreporter-failuresarecountedandschedulestaysongrid"></a>

##### ✅ `StatusReporter.FailuresAreCountedAndScheduleStaysOnGrid` — HTTP 실패 계수와 격자 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | — |
| **Given** | timeout·5xx·성공 순 응답, timeout은 4s 소모 |
| **When** | 21s·25s 전진 |
| **Then** | 실패 2회 누적, 격자 이동 없음, 파이프라인 상태 불변 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-statusreporter-throwingclientdoesnotstopreporting"></a>

##### ✅ `StatusReporter.ThrowingClientDoesNotStopReporting` — 예외 클라이언트도 보고 지속

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | — |
| **Given** | 첫 post에서 예외 |
| **When** | 25s 전진 |
| **Then** | 다음 격자에서 두 번째 post 호출 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-statusreporter-bootreportissentonceacrosssessions"></a>

##### ✅ `StatusReporter.BootReportIsSentOnceAcrossSessions` — 부팅 보고는 세션과 무관하게 1회

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | — |
| **Given** | 세션 3회 시작·종료 상태 변경 |
| **When** | 10s·15s 전진 |
| **Then** | 추가 부팅 보고 없이 25s에 최신 run_id 보고 |
| 바이너리 | `sv_unit_session_and_controller` |

<a id="t-sv-unit-session-and-controller-statusreporter-stopinterruptswaitandendsreporting"></a>

##### ✅ `StatusReporter.StopInterruptsWaitAndEndsReporting` — stop이 대기를 깨우고 보고 종료

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | H0 후 대기 중인 reporter |
| **When** | stop 2회 후 100s 전진 |
| **Then** | 추가 보고 없음 |
| 바이너리 | `sv_unit_session_and_controller` |

### `sv_unit_session_status_batch`

#### 스위트 `SessionStatusBatch` — 2/2 PASS · 3.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ValidatesModeAndInterval`](#t-sv-unit-session-status-batch-sessionstatusbatch-validatesmodeandinterval) | Status batch configuration | 0 | REQ-3.4 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PublishesOnDeadlineCommitStopAndDrain`](#t-sv-unit-session-status-batch-sessionstatusbatch-publishesondeadlinecommitstopanddrain) | Status cadence and final counters | 3.0 | REQ-3.4, REQ-3.6 | INV-1, INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-session-status-batch-sessionstatusbatch-validatesmodeandinterval"></a>

##### ✅ `SessionStatusBatch.ValidatesModeAndInterval` — Status batch configuration

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | INV-3 |
| **Given** | Default queue and status settings |
| **When** | Select zero, negative and overflowing intervals |
| **Then** | Zero is allowed and invalid settings are rejected before starting |
| 바이너리 | `sv_unit_session_status_batch` |

<a id="t-sv-unit-session-status-batch-sessionstatusbatch-publishesondeadlinecommitstopanddrain"></a>

##### ✅ `SessionStatusBatch.PublishesOnDeadlineCommitStopAndDrain` — Status cadence and final counters

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (3.0 ms) · ASan+UBSan ✅ PASS (9.0 ms) · Clang TSan ✅ PASS (10 ms) |
| 요구사항 | REQ-3.4, REQ-3.6 |
| 불변식 | INV-1, INV-6 |
| **Given** | Manual 25 fps clock and two encoders retaining all outputs until flush |
| **When** | Advance four ticks, commit, stop and join with 0 and 50 ms batches |
| **Then** | Pending ticks publish on commit and stop, and join includes delayed output |
| 바이너리 | `sv_unit_session_status_batch` |

### `sv_unit_spsc_and_batch_bench`

#### 스위트 `FanoutBench` — 1/1 PASS · 1,107 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`MutexAndSpsc`](#t-sv-unit-spsc-and-batch-bench-fanoutbench-mutexandspsc) | Set completion latency | 1,107 | REQ-3.3 | INV-1 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-spsc-and-batch-bench-fanoutbench-mutexandspsc"></a>

##### ✅ `FanoutBench.MutexAndSpsc` — Set completion latency

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1,107 ms) · ASan+UBSan ✅ PASS (1,284 ms) · Clang TSan ✅ PASS (1,317 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1 |
| **Given** | 16 independent encoder consumers |
| **When** | Send 2000 sets through each queue mode |
| **Then** | All channels receive every set in order |
| 측정 지표 | `mutex_p50_us` = **274.239** · `mutex_p99_us` = **421.724** · `mutex_p999_us` = **483.383** · `mutex_max_us` = **526.964** · `mutex_throughput_sets_per_s` = **3471.36643999** · `spsc_p50_us` = **270.531** · `spsc_p99_us` = **373.711** · `spsc_p999_us` = **522.18** · `spsc_max_us` = **586.54** · `spsc_throughput_sets_per_s` = **3782.97734605** |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

#### 스위트 `SpscFanout` — 4/4 PASS · 40 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`LogicalDepthAndAtomicAdmission`](#t-sv-unit-spsc-and-batch-bench-spscfanout-logicaldepthandatomicadmission) | Exact logical depth | 0 | REQ-3.3 | INV-1, INV-3, INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AbortReleasesQueuedPayloads`](#t-sv-unit-spsc-and-batch-bench-spscfanout-abortreleasesqueuedpayloads) | Abort discards pending jobs | 0 | REQ-3.3 | INV-6, INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ShutdownWakesConsumers`](#t-sv-unit-spsc-and-batch-bench-spscfanout-shutdownwakesconsumers) | Shutdown wakes idle channels | 40 | REQ-3.3, REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ConcurrentShutdown`](#t-sv-unit-spsc-and-batch-bench-spscfanout-concurrentshutdown) | Shutdown during transfer | 0 | REQ-3.3, REQ-3.6 | INV-1, INV-6 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-spsc-and-batch-bench-spscfanout-logicaldepthandatomicadmission"></a>

##### ✅ `SpscFanout.LogicalDepthAndAtomicAdmission` — Exact logical depth

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1, INV-3, INV-6 |
| **Given** | Depth one or three with the last encoder stalled |
| **When** | Reject incomplete and overflowing sets, resume and close |
| **Then** | Every channel drains exactly the admitted IDs |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

<a id="t-sv-unit-spsc-and-batch-bench-spscfanout-abortreleasesqueuedpayloads"></a>

##### ✅ `SpscFanout.AbortReleasesQueuedPayloads` — Abort discards pending jobs

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-6, INV-7 |
| **Given** | One acquired and two pending payloads |
| **When** | Abort twice and close |
| **Then** | Only the consumer retains ownership |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

<a id="t-sv-unit-spsc-and-batch-bench-spscfanout-shutdownwakesconsumers"></a>

##### ✅ `SpscFanout.ShutdownWakesConsumers` — Shutdown wakes idle channels

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (40 ms) · ASan+UBSan ✅ PASS (42 ms) · Clang TSan ✅ PASS (42 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | Two empty rings |
| **When** | Close or abort while consumers wait |
| **Then** | Both consumers receive end of stream |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

<a id="t-sv-unit-spsc-and-batch-bench-spscfanout-concurrentshutdown"></a>

##### ✅ `SpscFanout.ConcurrentShutdown` — Shutdown during transfer

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.3, REQ-3.6 |
| 불변식 | INV-1, INV-6 |
| **Given** | A producer and two active consumers |
| **When** | Close or abort after the first delivery |
| **Then** | Close drains every set and abort leaves only FIFO prefixes |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

#### 스위트 `SpscRing` — 3/3 PASS · 1.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`CapacityAndWraparound`](#t-sv-unit-spsc-and-batch-bench-spscring-capacityandwraparound) | Bounded FIFO | 0 | REQ-3.3 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`TransfersOnlyOnSuccess`](#t-sv-unit-spsc-and-batch-bench-spscring-transfersonlyonsuccess) | Move-only frame lifetime | 0 | REQ-3.1, REQ-3.3 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ThreadedFifo`](#t-sv-unit-spsc-and-batch-bench-spscring-threadedfifo) | Concurrent FIFO | 1.0 | REQ-3.3 | INV-1 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-spsc-and-batch-bench-spscring-capacityandwraparound"></a>

##### ✅ `SpscRing.CapacityAndWraparound` — Bounded FIFO

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (2.0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-3 |
| **Given** | Zero, small and non-power-of-two capacities |
| **When** | Fill each ring and cycle its head and tail |
| **Then** | All rounded slots are usable in FIFO order |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

<a id="t-sv-unit-spsc-and-batch-bench-spscring-transfersonlyonsuccess"></a>

##### ✅ `SpscRing.TransfersOnlyOnSuccess` — Move-only frame lifetime

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.1, REQ-3.3 |
| 불변식 | INV-3 |
| **Given** | A full ring of leased frames |
| **When** | Reject a hardware frame, pop and retry |
| **Then** | The caller retains rejected ownership and teardown releases pending frames |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

<a id="t-sv-unit-spsc-and-batch-bench-spscring-threadedfifo"></a>

##### ✅ `SpscRing.ThreadedFifo` — Concurrent FIFO

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (8.0 ms) · Clang TSan ✅ PASS (31 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | INV-1 |
| **Given** | One producer and one consumer |
| **When** | Transfer 120000 sequence numbers through 64 slots |
| **Then** | No gaps, duplicates or residual items |
| 측정 지표 | `items` = **120000** |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

#### 스위트 `StatusBench` — 1/1 PASS · 4.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`PerFrameAndBatched`](#t-sv-unit-spsc-and-batch-bench-statusbench-perframeandbatched) | Status publication cost | 4.0 | REQ-3.4 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-spsc-and-batch-bench-statusbench-perframeandbatched"></a>

##### ✅ `StatusBench.PerFrameAndBatched` — Status publication cost

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (4.0 ms) · ASan+UBSan ✅ PASS (35 ms) · Clang TSan ✅ PASS (90 ms) |
| 요구사항 | REQ-3.4 |
| 불변식 | — |
| **Given** | 16 encoder threads at a simulated 60 fps |
| **When** | Update every frame or publish counters every 50 ms |
| **Then** | The final partial batch preserves all channel rates |
| 측정 지표 | `per_frame_lock_us` = **1863.347** · `batched_atomic_us` = **335.54** · `board_lock_count_before` = **32000** · `board_lock_count_after` = **667** · `speedup_x` = **5.55327829767** |
| 바이너리 | `sv_unit_spsc_and_batch_bench` |

### `sv_unit_sync_and_assembler`

#### 스위트 `Accounting` — 1/1 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`IdentityHoldsAcrossEveryVerdict`](#t-sv-unit-sync-and-assembler-accounting-identityholdsacrosseveryverdict) | 모든 판정에 걸친 손실 회계 항등식 | 0 | REQ-3.2, REQ-3.3 | INV-3 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-sync-and-assembler-accounting-identityholdsacrosseveryverdict"></a>

##### ✅ `Accounting.IdentityHoldsAcrossEveryVerdict` — 모든 판정에 걸친 손실 회계 항등식

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | INV-3 |
| **Given** | 12틱 스크립트(timeout·missing·offset 각 2, 채널 1 정체 fanout) |
| **When** | 조립기→fanout 승인→SyncMonitor 관측 |
| **Then** | accepted 2, overload 4이며 expected = missing+timeout+offset+sync_passed 등 항등식 성립 |
| 바이너리 | `sv_unit_sync_and_assembler` |

#### 스위트 `CommonTraits` — 5/5 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`PromotesOnlyWhenAllChannelsShareDomainAndEvent`](#t-sv-unit-sync-and-assembler-commontraits-promotesonlywhenallchannelssharedomainandevent) | 전 채널 동일 도메인·이벤트일 때만 hardware 승격 | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PartialHardwareChannelsAreNotPromoted`](#t-sv-unit-sync-and-assembler-commontraits-partialhardwarechannelsarenotpromoted) | 일부 hardware 채널은 승격 불가 | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`DomainOrEventMismatchBlocksPromotion`](#t-sv-unit-sync-and-assembler-commontraits-domainoreventmismatchblockspromotion) | 도메인·이벤트 불일치 시 승격 차단 | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SourceClockPromotionFollowsTheSameRule`](#t-sv-unit-sync-and-assembler-commontraits-sourceclockpromotionfollowsthesamerule) | source_clock 승격도 동일 규칙 | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`UniformBasesAreKept`](#t-sv-unit-sync-and-assembler-commontraits-uniformbasesarekept) | 균일한 기준은 유지 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-sync-and-assembler-commontraits-promotesonlywhenallchannelssharedomainandevent"></a>

##### ✅ `CommonTraits.PromotesOnlyWhenAllChannelsShareDomainAndEvent` — 전 채널 동일 도메인·이벤트일 때만 hardware 승격

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | 3채널 모두 ptp0/fsync hardware |
| **When** | common_traits 계산 |
| **Then** | Hardware 기준, exposure_verified=true |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-commontraits-partialhardwarechannelsarenotpromoted"></a>

##### ✅ `CommonTraits.PartialHardwareChannelsAreNotPromoted` — 일부 hardware 채널은 승격 불가

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | hardware 2채널 + host_observation 또는 simulation 1채널 |
| **When** | common_traits 계산 |
| **Then** | Hardware·SourceClock으로 승격되지 않고 exposure 미검증 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-commontraits-domainoreventmismatchblockspromotion"></a>

##### ✅ `CommonTraits.DomainOrEventMismatchBlocksPromotion` — 도메인·이벤트 불일치 시 승격 차단

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | 도메인 또는 기준 이벤트가 다르거나 빈 hardware 채널 |
| **When** | common_traits 계산 |
| **Then** | Hardware로 승격되지 않음 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-commontraits-sourceclockpromotionfollowsthesamerule"></a>

##### ✅ `CommonTraits.SourceClockPromotionFollowsTheSameRule` — source_clock 승격도 동일 규칙

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | 동일 도메인 source_clock 2채널 |
| **When** | 공통 계산 후 한 채널 도메인 변경 |
| **Then** | 동일하면 SourceClock, 다르면 승격 안 됨 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-commontraits-uniformbasesarekept"></a>

##### ✅ `CommonTraits.UniformBasesAreKept` — 균일한 기준은 유지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 모두 simulation 또는 모두 host_observation |
| **When** | common_traits 계산 |
| **Then** | 해당 기준 유지, host_observation은 exposure 미검증 |
| 바이너리 | `sv_unit_sync_and_assembler` |

#### 스위트 `FrameSetAssembler` — 8/8 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`OffsetBoundaryAtPlusMinusOneNanosecond`](#t-sv-unit-sync-and-assembler-framesetassembler-offsetboundaryatplusminusonenanosecond) | 2ms 경계값 통과 및 2ms+1ns 거부 | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`CustomMaxOffset`](#t-sv-unit-sync-and-assembler-framesetassembler-custommaxoffset) | 사용자 지정 최대 오프셋 | 0 | REQ-3.2 | INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AcceptedSetCarriesOneJobPerChannel`](#t-sv-unit-sync-and-assembler-framesetassembler-acceptedsetcarriesonejobperchannel) | 승인 세트는 채널당 작업 1개 | 0 | REQ-3.2 | INV-1 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`DroppedSetReturnsEveryLease`](#t-sv-unit-sync-and-assembler-framesetassembler-droppedsetreturnseverylease) | 폐기 세트는 lease 전부 반환 | 0 | REQ-3.2 | INV-7 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AbsentInputIsTimeout`](#t-sv-unit-sync-and-assembler-framesetassembler-absentinputistimeout) | 입력 부재는 timeout | 0 | REQ-3.2 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PublishPastDeadlineIsTimeout`](#t-sv-unit-sync-and-assembler-framesetassembler-publishpastdeadlineistimeout) | 마감 초과 게시는 timeout | 0 | REQ-3.2 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ReasonPriorityTimeoutMissingOffset`](#t-sv-unit-sync-and-assembler-framesetassembler-reasonprioritytimeoutmissingoffset) | 폐기 사유 우선순위 timeout &gt; missing &gt; offset | 0 | REQ-3.2 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`NeverReportsOverloadItself`](#t-sv-unit-sync-and-assembler-framesetassembler-neverreportsoverloaditself) | 조립기는 overload를 판정하지 않음 | 0 | REQ-3.2 | INV-3 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-offsetboundaryatplusminusonenanosecond"></a>

##### ✅ `FrameSetAssembler.OffsetBoundaryAtPlusMinusOneNanosecond` — 2ms 경계값 통과 및 2ms+1ns 거부

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | 3채널 동일 tick에 최대 오프셋 1,999,999 / 2,000,000 / 2,000,001ns 주입 |
| **When** | FrameSetAssembler::assemble 호출 |
| **Then** | 1,999,999·2,000,000ns는 accepted, 2,000,001ns는 dropped(offset)이며 작업 없음 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-custommaxoffset"></a>

##### ✅ `FrameSetAssembler.CustomMaxOffset` — 사용자 지정 최대 오프셋

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-4 |
| **Given** | max_offset 500,000ns 조립기 |
| **When** | 500,000ns / 500,001ns 오프셋 조립 |
| **Then** | 경계값은 accepted, +1ns는 offset으로 폐기 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-acceptedsetcarriesonejobperchannel"></a>

##### ✅ `FrameSetAssembler.AcceptedSetCarriesOneJobPerChannel` — 승인 세트는 채널당 작업 1개

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-1 |
| **Given** | tick 42, segment 3의 3채널 정상 프레임 |
| **When** | assemble 호출 |
| **Then** | 채널 순서대로 같은 set_id·segment_id 작업 3개, 해제 시 lease 전부 반환 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-droppedsetreturnseverylease"></a>

##### ✅ `FrameSetAssembler.DroppedSetReturnsEveryLease` — 폐기 세트는 lease 전부 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-7 |
| **Given** | 슬롯 3개 풀과 9ms 오프셋 프레임 |
| **When** | assemble 호출 |
| **Then** | offset 폐기, 작업 없음, 가용 슬롯 3 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-absentinputistimeout"></a>

##### ✅ `FrameSetAssembler.AbsentInputIsTimeout` — 입력 부재는 timeout

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3 |
| **Given** | 채널 1 입력이 nullopt |
| **When** | assemble 호출 |
| **Then** | timeout 폐기, lease 전부 반환 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-publishpastdeadlineistimeout"></a>

##### ✅ `FrameSetAssembler.PublishPastDeadlineIsTimeout` — 마감 초과 게시는 timeout

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3 |
| **Given** | 한 채널이 마감+1ns 게시 / 모두 정확히 마감에 게시 |
| **When** | 각각 assemble 호출 |
| **Then** | 마감+1ns는 timeout, 정확히 마감은 accepted |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-reasonprioritytimeoutmissingoffset"></a>

##### ✅ `FrameSetAssembler.ReasonPriorityTimeoutMissingOffset` — 폐기 사유 우선순위 timeout &gt; missing &gt; offset

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3 |
| **Given** | 사유가 겹친 4가지 입력 조합 |
| **When** | 각각 assemble 호출 |
| **Then** | timeout, timeout, missing(마스크 bit1), offset 순으로 판정 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-framesetassembler-neverreportsoverloaditself"></a>

##### ✅ `FrameSetAssembler.NeverReportsOverloadItself` — 조립기는 overload를 판정하지 않음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3 |
| **Given** | 오프셋 0인 정상 3채널 |
| **When** | assemble 호출 |
| **Then** | drop_reason은 None(overload는 fanout 몫) |
| 바이너리 | `sv_unit_sync_and_assembler` |

#### 스위트 `SyncMonitor` — 13/13 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`LocksOnThirtiethConsecutivePass`](#t-sv-unit-sync-and-assembler-syncmonitor-locksonthirtiethconsecutivepass) | 연속 30회 통과 시 lock | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`OverloadCountsAsSyncPass`](#t-sv-unit-sync-and-assembler-syncmonitor-overloadcountsassyncpass) | overload는 동기 통과로 계산 | 0 | REQ-3.2 | INV-3 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`FailureInterruptsLockStreak`](#t-sv-unit-sync-and-assembler-syncmonitor-failureinterruptslockstreak) | 실패가 lock 연속 기록을 끊음 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`UnlocksOnThirdConsecutiveFailure`](#t-sv-unit-sync-and-assembler-syncmonitor-unlocksonthirdconsecutivefailure) | 연속 3회 실패 시 unlock | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PassBetweenFailuresResetsUnlockCount`](#t-sv-unit-sync-and-assembler-syncmonitor-passbetweenfailuresresetsunlockcount) | 실패 사이 통과는 unlock 계수 초기화 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StopUnlocksImmediately`](#t-sv-unit-sync-and-assembler-syncmonitor-stopunlocksimmediately) | stop 즉시 unlock | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ExpiryUnlocksWithoutFreshSamples`](#t-sv-unit-sync-and-assembler-syncmonitor-expiryunlockswithoutfreshsamples) | 신선도 만료 시 unlock | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`GenerationChangeUnlocksAndRequiresNewStreak`](#t-sv-unit-sync-and-assembler-syncmonitor-generationchangeunlocksandrequiresnewstreak) | 세대 변경 시 unlock 후 재시작 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`MaxAndP99IncludeOffsetViolations`](#t-sv-unit-sync-and-assembler-syncmonitor-maxandp99includeoffsetviolations) | max·p99에 오프셋 위반 포함 | 0 | REQ-3.2 | INV-3, INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`BoundsOffsetStorageAndKeepsViolationsAfterPromotion`](#t-sv-unit-sync-and-assembler-syncmonitor-boundsoffsetstorageandkeepsviolationsafterpromotion) | 장시간 관측 시 오프셋 통계 | 0 | REQ-3.2 | INV-3, INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`HistogramUsesNearestRankAcrossCoarseAndOverflowBuckets`](#t-sv-unit-sync-and-assembler-syncmonitor-histogramusesnearestrankacrosscoarseandoverflowbuckets) | 히스토그램의 p99 순위 경계 | 0 | REQ-3.2 | INV-3, INV-4 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`ReportsSourceTraits`](#t-sv-unit-sync-and-assembler-syncmonitor-reportssourcetraits) | 소스 traits 보고 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`EmptyMonitorIsUnlockedAndConsistent`](#t-sv-unit-sync-and-assembler-syncmonitor-emptymonitorisunlockedandconsistent) | 빈 모니터는 unlocked·일관 | 0 | REQ-3.2 | INV-3 | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-locksonthirtiethconsecutivepass"></a>

##### ✅ `SyncMonitor.LocksOnThirtiethConsecutivePass` — 연속 30회 통과 시 lock

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 새 SyncMonitor |
| **When** | 통과 세트 29회 후 1회 추가 관측 |
| **Then** | 29회는 unlocked, 30회에 locked |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-overloadcountsassyncpass"></a>

##### ✅ `SyncMonitor.OverloadCountsAsSyncPass` — overload는 동기 통과로 계산

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3 |
| **Given** | accepted와 overload가 번갈아 30회 |
| **When** | sync_status 조회 |
| **Then** | locked, sync_passed 30 = accepted 15 + overload 15, 회계 항등식 성립 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-failureinterruptslockstreak"></a>

##### ✅ `SyncMonitor.FailureInterruptsLockStreak` — 실패가 lock 연속 기록을 끊음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 통과 29회 후 missing 1회 |
| **When** | 통과 1회 추가 |
| **Then** | 연속 기록이 재시작되어 unlocked |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-unlocksonthirdconsecutivefailure"></a>

##### ✅ `SyncMonitor.UnlocksOnThirdConsecutiveFailure` — 연속 3회 실패 시 unlock

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | locked 상태 모니터 |
| **When** | offset·timeout·missing 연속 관측 |
| **Then** | 2회까지 locked, 3회째 unlocked |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-passbetweenfailuresresetsunlockcount"></a>

##### ✅ `SyncMonitor.PassBetweenFailuresResetsUnlockCount` — 실패 사이 통과는 unlock 계수 초기화

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | locked 상태 모니터 |
| **When** | 실패 2회+통과 1회를 3라운드 반복 |
| **Then** | locked 유지 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-stopunlocksimmediately"></a>

##### ✅ `SyncMonitor.StopUnlocksImmediately` — stop 즉시 unlock

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 40회 통과로 locked |
| **When** | stop() 호출 |
| **Then** | 즉시 unlocked |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-expiryunlockswithoutfreshsamples"></a>

##### ✅ `SyncMonitor.ExpiryUnlocksWithoutFreshSamples` — 신선도 만료 시 unlock

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | freshness 1s, locked 상태 |
| **When** | 0.5s 후와 2s 후 sync_status 조회 |
| **Then** | 0.5s는 locked, 2s는 unlocked |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-generationchangeunlocksandrequiresnewstreak"></a>

##### ✅ `SyncMonitor.GenerationChangeUnlocksAndRequiresNewStreak` — 세대 변경 시 unlock 후 재시작

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | locked 상태 모니터 |
| **When** | generation_changed() 후 통과 1회, 이후 29회 추가 |
| **Then** | 즉시 unlocked, 새 연속 30회에서 다시 locked |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-maxandp99includeoffsetviolations"></a>

##### ✅ `SyncMonitor.MaxAndP99IncludeOffsetViolations` — max·p99에 오프셋 위반 포함

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3, INV-4 |
| **Given** | 1ms 통과 98회 + 7ms offset 위반 2회 |
| **When** | sync_status 조회 |
| **Then** | max·p99 = 7ms, dropped.offset 2, expected 100, 회계 항등식 성립 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-boundsoffsetstorageandkeepsviolationsafterpromotion"></a>

##### ✅ `SyncMonitor.BoundsOffsetStorageAndKeepsViolationsAfterPromotion` — 장시간 관측 시 오프셋 통계

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (47 ms) · Clang TSan ✅ PASS (95 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3, INV-4 |
| **Given** | 4096개까지 정확한 오프셋을 저장 |
| **When** | 위반을 포함해 100000개를 관측 |
| **Then** | 저장 공간은 고정되고 p99 오차는 0.002ms 이내이며 최댓값은 정확함 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-histogramusesnearestrankacrosscoarseandoverflowbuckets"></a>

##### ✅ `SyncMonitor.HistogramUsesNearestRankAcrossCoarseAndOverflowBuckets` — 히스토그램의 p99 순위 경계

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (3.0 ms) · Clang TSan ✅ PASS (7.0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3, INV-4 |
| **Given** | 4950개는 10.19ms, 50개는 1초 초과 |
| **When** | 1초를 초과한 관측값을 하나 추가 |
| **Then** | p99가 10.1ms에서 1000ms로 변경됨 |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-reportssourcetraits"></a>

##### ✅ `SyncMonitor.ReportsSourceTraits` — 소스 traits 보고

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | host_observation traits로 생성한 모니터 |
| **When** | 관측 1회 후 조회 |
| **Then** | sync_basis host_observation, exposure_verified=false |
| 바이너리 | `sv_unit_sync_and_assembler` |

<a id="t-sv-unit-sync-and-assembler-syncmonitor-emptymonitorisunlockedandconsistent"></a>

##### ✅ `SyncMonitor.EmptyMonitorIsUnlockedAndConsistent` — 빈 모니터는 unlocked·일관

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | INV-3 |
| **Given** | 관측 없는 모니터 |
| **When** | sync_status 조회 |
| **Then** | unlocked, expected 0, 회계 항등식 성립 |
| 바이너리 | `sv_unit_sync_and_assembler` |

### `sv_unit_time_and_clock`

#### 스위트 `FakeClock` — 3/3 PASS · 1.0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`ManualModeBlocksUntilAdvanced`](#t-sv-unit-time-and-clock-fakeclock-manualmodeblocksuntiladvanced) | 수동 FakeClock은 전진 전까지 대기 | 0 | REQ-3.7 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`StopCancelsBlockedWait`](#t-sv-unit-time-and-clock-fakeclock-stopcancelsblockedwait) | StopState 취소가 FakeClock 대기를 해제 | 1.0 | REQ-3.7 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`AutoAdvanceJumpsToDeadline`](#t-sv-unit-time-and-clock-fakeclock-autoadvancejumpstodeadline) | AutoAdvance FakeClock은 마감으로 점프 | 0 | REQ-3.7 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-time-and-clock-fakeclock-manualmodeblocksuntiladvanced"></a>

##### ✅ `FakeClock.ManualModeBlocksUntilAdvanced` — 수동 FakeClock은 전진 전까지 대기

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.7 |
| 불변식 | — |
| **Given** | Manual 모드 FakeClock과 40ms 마감 대기 스레드 |
| **When** | 39ms 전진 후 1ms 추가 전진 |
| **Then** | 39ms에서는 계속 대기, 40ms 도달 시 true로 깨어나고 now가 마감과 같음 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-fakeclock-stopcancelsblockedwait"></a>

##### ✅ `FakeClock.StopCancelsBlockedWait` — StopState 취소가 FakeClock 대기를 해제

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (1.0 ms) · ASan+UBSan ✅ PASS (1.0 ms) · Clang TSan ✅ PASS (1.0 ms) |
| 요구사항 | REQ-3.7 |
| 불변식 | INV-6 |
| **Given** | 1시간 마감으로 대기 중인 스레드 |
| **When** | StopState::request_stop() 호출 |
| **Then** | 대기가 false로 즉시 반환되고 시간은 전진하지 않음 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-fakeclock-autoadvancejumpstodeadline"></a>

##### ✅ `FakeClock.AutoAdvanceJumpsToDeadline` — AutoAdvance FakeClock은 마감으로 점프

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.7 |
| 불변식 | — |
| **Given** | AutoAdvance 모드 FakeClock |
| **When** | 3s 마감 대기 후 과거 1s 마감 대기 |
| **Then** | 3s로 점프하고 과거 마감에서는 되돌아가지 않으며 utc_now도 3s 전진 |
| 바이너리 | `sv_unit_time_and_clock` |

#### 스위트 `RelativeNs` — 1/1 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`SignedDifference`](#t-sv-unit-time-and-clock-relativens-signeddifference) | relative_ns 부호 있는 차이 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-time-and-clock-relativens-signeddifference"></a>

##### ✅ `RelativeNs.SignedDifference` — relative_ns 부호 있는 차이

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 원점 T=5s |
| **When** | 원점 ±3ns 시각의 relative_ns 계산 |
| **Then** | +3과 -3 반환 |
| 바이너리 | `sv_unit_time_and_clock` |

#### 스위트 `SegmentClock` — 5/5 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`HalfOpenIntervalBoundaries`](#t-sv-unit-time-and-clock-segmentclock-halfopenintervalboundaries) | 구간 반개구간 [kD,(k+1)D) 경계 | 0 | REQ-3.3 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`NegativeRelativeTimesAreExcluded`](#t-sv-unit-time-and-clock-segmentclock-negativerelativetimesareexcluded) | T0 이전 표본은 구간에서 제외 | 0 | REQ-3.3 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`VideoSegmentsUseScheduledTargetForNtsc`](#t-sv-unit-time-and-clock-segmentclock-videosegmentsusescheduledtargetforntsc) | 영상 구간은 예정 target_ns 기준 | 0 | REQ-3.2, REQ-3.3 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`SensorSegmentsAreRelativeToT0`](#t-sv-unit-time-and-clock-segmentclock-sensorsegmentsarerelativetot0) | 센서 구간은 T0 상대 표본 시각 기준 | 0 | REQ-3.3 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`VideoAndSensorShareOneBoundaryFunction`](#t-sv-unit-time-and-clock-segmentclock-videoandsensorshareoneboundaryfunction) | 영상·센서 구간 경계 함수 공유 | 0 | REQ-3.2, REQ-3.3 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-time-and-clock-segmentclock-halfopenintervalboundaries"></a>

##### ✅ `SegmentClock.HalfOpenIntervalBoundaries` — 구간 반개구간 [kD,(k+1)D) 경계

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | — |
| **Given** | D=2s SegmentClock |
| **When** | 경계 ±1ns 상대 시각을 segment_for_ns로 매핑 |
| **Then** | D-1ns→0, D→1, 2D-1ns→1, 2D→2 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-segmentclock-negativerelativetimesareexcluded"></a>

##### ✅ `SegmentClock.NegativeRelativeTimesAreExcluded` — T0 이전 표본은 구간에서 제외

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | — |
| **Given** | D=2s SegmentClock |
| **When** | -1ns, -2s 상대 시각을 매핑 |
| **Then** | 예외 또는 UINT64_MAX 표지로 어떤 구간에도 배정되지 않음 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-segmentclock-videosegmentsusescheduledtargetforntsc"></a>

##### ✅ `SegmentClock.VideoSegmentsUseScheduledTargetForNtsc` — 영상 구간은 예정 target_ns 기준

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | — |
| **Given** | 29.97fps·25fps TickSchedule과 180s·2s SegmentClock |
| **When** | 경계 직전·직후 tick의 video_segment 계산 |
| **Then** | tick 5394→0, 5395→1(NTSC), 49→0, 50→1, 124→2(25fps) |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-segmentclock-sensorsegmentsarerelativetot0"></a>

##### ✅ `SegmentClock.SensorSegmentsAreRelativeToT0` — 센서 구간은 T0 상대 표본 시각 기준

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.3 |
| 불변식 | — |
| **Given** | T0=1000s, D=2s SegmentClock |
| **When** | T0 전후 경계 시각의 sensor_segment 계산 |
| **Then** | T0와 T0+D-1ns→0, T0+D→1, T0-1ns는 제외 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-segmentclock-videoandsensorshareoneboundaryfunction"></a>

##### ✅ `SegmentClock.VideoAndSensorShareOneBoundaryFunction` — 영상·센서 구간 경계 함수 공유

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2, REQ-3.3 |
| 불변식 | — |
| **Given** | T0=7s, D=10s, 29.97fps |
| **When** | 0~2000 tick의 video_segment와 해당 target 시각의 sensor_segment 비교 |
| **Then** | 모든 tick에서 두 구간 번호가 동일 |
| 바이너리 | `sv_unit_time_and_clock` |

#### 스위트 `StopStateContract` — 2/2 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`WaitReturnsFalseAfterStop`](#t-sv-unit-time-and-clock-stopstatecontract-waitreturnsfalseafterstop) | 정지 후 대기는 false 반환 | 0 | REQ-3.6 | INV-6 | ✅ PASS | ✅ PASS |
| ✅ PASS | [`PastDeadlineReturnsTrue`](#t-sv-unit-time-and-clock-stopstatecontract-pastdeadlinereturnstrue) | 지난 마감 대기는 true 반환 | 0 | REQ-3.6 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-time-and-clock-stopstatecontract-waitreturnsfalseafterstop"></a>

##### ✅ `StopStateContract.WaitReturnsFalseAfterStop` — 정지 후 대기는 false 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | INV-6 |
| **Given** | 새 StopState |
| **When** | request_stop() 후 1시간 마감 wait_until |
| **Then** | stop_requested()가 true이고 wait_until은 즉시 false |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-stopstatecontract-pastdeadlinereturnstrue"></a>

##### ✅ `StopStateContract.PastDeadlineReturnsTrue` — 지난 마감 대기는 true 반환

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.6 |
| 불변식 | — |
| **Given** | 정지되지 않은 StopState |
| **When** | 1초 전 마감으로 wait_until |
| **Then** | 즉시 true 반환 |
| 바이너리 | `sv_unit_time_and_clock` |

#### 스위트 `TickSchedule` — 4/4 PASS · 0 ms

| 상태 | 케이스 | 시나리오 | ms | REQ | INV | ASan+UBSan | Clang TSan |
|---|---|---|---:|---|---|---|---|
| ✅ PASS | [`IntegerRatesAreExact`](#t-sv-unit-time-and-clock-tickschedule-integerratesareexact) | 정수 fps 틱 목표 시각 정확성 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`NtscRateFloorsWithoutDrift`](#t-sv-unit-time-and-clock-tickschedule-ntscratefloorswithoutdrift) | 29.97fps 누적 드리프트 없음 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`LargeTicksDoNotOverflowIntermediateProducts`](#t-sv-unit-time-and-clock-tickschedule-largeticksdonotoverflowintermediateproducts) | 대형 틱 중간 곱 오버플로 방지 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |
| ✅ PASS | [`TargetIsOffsetFromT0`](#t-sv-unit-time-and-clock-tickschedule-targetisoffsetfromt0) | 목표 시각은 T0 기준 오프셋 | 0 | REQ-3.2 | — | ✅ PASS | ✅ PASS |

<a id="t-sv-unit-time-and-clock-tickschedule-integerratesareexact"></a>

##### ✅ `TickSchedule.IntegerRatesAreExact` — 정수 fps 틱 목표 시각 정확성

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 25/1, 30/1 fps TickSchedule |
| **When** | target_ns(tick)과 period_ns() 계산 |
| **Then** | 40,000,000ns·33,333,333ns 등 바닥값과 정확히 일치 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-tickschedule-ntscratefloorswithoutdrift"></a>

##### ✅ `TickSchedule.NtscRateFloorsWithoutDrift` — 29.97fps 누적 드리프트 없음

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (5.0 ms) · Clang TSan ✅ PASS (10 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | 30000/1001 fps TickSchedule |
| **When** | 0~90,000 틱의 목표 시각을 순회 |
| **Then** | 틱 간격은 33,366,666 또는 33,366,667ns이고 30,000틱마다 정확히 1001s 전진 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-tickschedule-largeticksdonotoverflowintermediateproducts"></a>

##### ✅ `TickSchedule.LargeTicksDoNotOverflowIntermediateProducts` — 대형 틱 중간 곱 오버플로 방지

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | tick×den×1e9가 64비트를 넘는 틱 값 |
| **When** | target_ns(tick) 계산 |
| **Then** | 분해 연산 결과가 정확한 기대값과 일치 |
| 바이너리 | `sv_unit_time_and_clock` |

<a id="t-sv-unit-time-and-clock-tickschedule-targetisoffsetfromt0"></a>

##### ✅ `TickSchedule.TargetIsOffsetFromT0` — 목표 시각은 T0 기준 오프셋

| 항목 | 내용 |
|---|---|
| 상태 | Release ✅ PASS (0 ms) · ASan+UBSan ✅ PASS (0 ms) · Clang TSan ✅ PASS (0 ms) |
| 요구사항 | REQ-3.2 |
| 불변식 | — |
| **Given** | T0=100s, 25fps TickSchedule |
| **When** | target(t0, tick) 계산 |
| **Then** | t0 + tick×40ms와 일치 |
| 바이너리 | `sv_unit_time_and_clock` |

## 6. 명세 품질 점검

| 점검 | 건수 |
|---|---:|
| `SV_SPEC` 미부착 케이스 | 0 |
| Given/When/Then 일부 누락 | 0 |
| 알 수 없는 REQ/INV ID | 0 |
| 입력 경고 | 0 |

## 7. TDD 개발 워크플로우

```mermaid
flowchart LR
    R["RED — 실패하는 GTest + SV_SPEC 작성"] --> G["GREEN — 최소 구현으로 통과"]
    G --> F["REFACTOR — 중복 제거 · 계약 유지"]
    F --> L["LIVING DOC — run_gtest_docs.sh로 명세 동기화"]
    L --> R
```

1. **Red** — 요구사항(`REQ-3.x`)과 불변식(`INV-n`)을 먼저 정하고 `SV_SPEC(req, inv, title, given, when, then)`을 첫 줄에 둔 GTest를 작성합니다. `bash tools/tdd_loop.sh release 'Suite.*'`가 빨간 **RED** 배너와 실패 위치를 보여줘야 합니다.
2. **Green** — 테스트를 통과시키는 최소 구현을 넣고 같은 명령으로 초록 **GREEN** 배너를 확인합니다. 증분 빌드(`cmake --build --preset <preset> --parallel 8`)만 수행하므로 루프가 빠릅니다.
3. **Refactor** — 동작을 유지한 채 구조를 정리합니다. 시간 민감 테스트는 `ctest --preset release -L integration`(RUN_SERIAL 유지)으로, 경쟁 조건은 `tsan` 프리셋으로 재확인합니다.
4. **Living Doc** — `--docs`를 붙이면 이 문서와 `gtest_summary.json`이 실측 결과로 재생성됩니다.

```bash
# TDD 루프: 빌드 → 필터 실행 → (선택) 명세서 동기화
bash tools/tdd_loop.sh release 'CorePipelineE2E.*'
bash tools/tdd_loop.sh tsan 'BoundedQueue*:EncodeFanout*' --docs

# 전체 Living Documentation 재생성 (Release + 있으면 ASan+UBSan/TSan 교차 표시)
bash tools/run_gtest_docs.sh
SV_DOCS_STRICT=1 bash tools/run_gtest_docs.sh   # REQ/INV 미커버 시 실패

# 생성기 직접 호출
python3 tools/gen_gtest_docs.py --json-dir <release-json-dir> \
    [--asan-json-dir <dir>] [--tsan-json-dir <dir>] \
    --out-md docs/TEST_SPECIFICATION.md --out-json docs/reports/gtest/gtest_summary.json --strict-coverage
```

| 종료 코드 | 의미 |
|---:|---|
| 0 | 모든 테스트 통과 (strict 모드면 모든 REQ/INV에 PASS 케이스 존재) |
| 1 | 한 변형 이상에서 FAIL 존재 |
| 2 | `--strict-coverage`: PASS 케이스가 없는 REQ/INV 존재 |
| 3 | 1과 2 동시 |
| 4 | 입력 오류 (읽을 수 있는 GTest JSON 없음) |

---

_Generated by `tools/gen_gtest_docs.py` (schema v1) at 2026-12-13T06:06:06Z._

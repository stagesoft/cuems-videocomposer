/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
 *
 * This file is part of cuems-videocomposer.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "TestFramework.h"
#include "../input/PacketReserve.h"
#include <cstdlib>

// Forward declarations of test functions
extern bool test_LayerManager_AddLayer();
extern bool test_LayerManager_RemoveLayer();
extern bool test_LayerManager_ZOrder();
extern bool test_LayerManager_DuplicateLayer();
extern bool test_LayerManager_Reorder();
extern bool test_LayerManager_ResolveLiveCueId();
extern bool test_LayerManager_ResolveAbsentDigitUuidIsNotAnIntegerId();
extern bool test_LayerManager_ResolveIntegerId();
extern bool test_LayerManager_ResolveMalformedOrMissing();
extern bool test_LayerManager_ResolveCueIdWinsOverIntegerId();
extern bool test_LayerManager_ResolveAfterRemovalIsGone();

extern bool test_VideoLayer_PlayPause();
extern bool test_VideoLayer_Seek();
extern bool test_VideoLayer_TimeOffset();
extern bool test_VideoLayer_TimeScale();
extern bool test_VideoLayer_Wraparound();
extern bool test_VideoLayer_Reverse();
extern bool test_VideoLayer_SyncUpdate();

extern bool test_ConfigurationManager_Defaults();
extern bool test_ConfigurationManager_SetGet();
extern bool test_ConfigurationManager_Override();
extern bool test_ConfigurationManager_NonExistent();
extern bool test_DisplayBackend_SelectionIgnoresEnvironment();
extern bool test_DisplayBackend_SelectionRejectsUnknownValues();
extern bool test_DisplayBackend_ParserAcceptsValidForms();
extern bool test_DisplayBackend_ParserRejectsBadValues();
extern bool test_DisplayBackend_ExplicitDesktopFailureTriesNothingElse();
// 1amfwm7hrv0: the canvas follows display.conf, connected or not
extern bool test_CanvasSize_AC1_EngineFixturesClassified();
extern bool test_CanvasSize_AC1_DeclaredEqualsEngineCanvas();
extern bool test_CanvasSize_AC1b_SpacesAroundEquals();
extern bool test_CanvasSize_AC1b_ColonForEquals();
extern bool test_CanvasSize_AC1b_IndentedLineAfterRegion();
extern bool test_CanvasSize_AC1b_TextAfterTheNumbers();
extern bool test_CanvasSize_AC1b_CommaAfterTheNumbers();
extern bool test_CanvasSize_AC1b_RepeatedKey();
extern bool test_CanvasSize_AC1b_RepeatedSection();
extern bool test_CanvasSize_AC1b_CarriageReturn();
extern bool test_CanvasSize_AC1b_RegionUnderAnotherHeader();
extern bool test_CanvasSize_AC1b_ThirdReviewFile();
extern bool test_CanvasSize_AC2_NoneMissing();
extern bool test_CanvasSize_AC2_RightMostMissing();
extern bool test_CanvasSize_AC2_TwoRightMostMissing();
extern bool test_CanvasSize_AC2_AllButTheFirstMissing();
extern bool test_CanvasSize_AC2_LeftOneMissing();
extern bool test_CanvasSize_AC2_MiddleOneMissing();
extern bool test_CanvasSize_AC2_Test3OriginalFile();
extern bool test_CanvasSize_AC2_MissingOutputReportedW1();
extern bool test_CanvasSize_AC3_AllDrivenIsTodaysCanvas();
extern bool test_CanvasSize_AC3_GeneratedFileSaysNothing();
extern bool test_CanvasSize_AC3_DisabledWithoutRegionSaysNothing();
extern bool test_CanvasSize_AC3c_LayoutGateKeepsTodaysCanvas();
extern bool test_CanvasSize_AC3c_LayoutGateReportedW5();
extern bool test_CanvasSize_AC3d_ZeroWidthKeepsTodaysCanvas();
extern bool test_CanvasSize_AC3d_ZeroWidthReportedW3();
extern bool test_CanvasSize_AC3d_CanvasSizeKeepsTodaysCanvas();
extern bool test_CanvasSize_AC3d_CanvasSizeReportedW4();
extern bool test_CanvasSize_AC1b_NotPlainReportedW2();
extern bool test_CanvasSize_AC11a_BeyondTheLimitNotAttempted();
extern bool test_CanvasSize_AC11b_FailedAttemptFallsBack();
extern bool test_CanvasSize_AC11_NothingAllocatableIsNone();
extern bool test_CanvasSize_AC16_UnlistedConnectedGetsNoSurface();
extern bool test_CanvasSize_AC16_UnlistedLargerOutputDoesNotGrowTheCanvas();
extern bool test_CanvasSize_AC16_ExceptionDrivesUnlistedAsToday();
extern bool test_CanvasSize_AC16_ExceptionReportedError();
extern bool test_CanvasSize_AC16_NotCustomKeepsUnlisted();
extern bool test_CanvasSize_AC16_DisabledStillNoSurface();
extern bool test_CanvasSize_D6_UnusedCrtcSwitchedOff();
extern bool test_CanvasSize_D6_CrtcOfADrivenOutputLeftAlone();
extern bool test_CanvasSize_D6_NoCrtcNothingToDo();
extern bool test_CanvasSize_D6_EachCrtcOnce();
extern bool test_CanvasSize_Review_SpaceAfterEqualsNotPlain();
extern bool test_CanvasSize_Review_W3ForDrivenNonPlainSection();
extern bool test_CanvasSize_Review_UnreadableRegionW3SaysEngineUnknown();
extern bool test_CanvasSize_Review_SpacedKeyNoW3();
extern bool test_CanvasSize_Review_W3FromTheVcsOwnReading();
extern bool test_CanvasSize_Review_W3FromARegionUnderAnotherHeader();
extern bool test_CanvasSize_Review_TabAfterEqualsNotPlain();

// CPU upload same tick, once per layer (1amfwm7hg3u)
extern bool test_CpuUpload_a_NewIdentityUploadsThisDraw();
extern bool test_CpuUpload_b_SameIdentitySkips();
extern bool test_CpuUpload_c_TextureRecreationForcesUpload();
extern bool test_CpuUpload_d_NewSourceForcesUpload();
extern bool test_CpuUpload_d_PreparedPixelsForceUpload();
extern bool test_CpuUpload_e_MapFailedDirectNotRecorded();
extern bool test_CpuUpload_e_UnmapFailedDirectNotRecorded();
extern bool test_CpuUpload_e_NoPboDirectIsRecorded();
extern bool test_CpuUpload_f_WarningOncePerLayerPer10s();
extern bool test_CpuUpload_StatsLineEvery60s();
extern bool test_CpuUpload_PlaybackSourceGenerationBumpsOnSetInputSource();
extern bool test_CpuUpload_PlaybackFrameGenerationBumpsOnEachLoad();
extern bool test_CpuUpload_PlaybackSharedSecondaryFollowsDriverCache();
extern bool test_CpuUpload_DisplayPreparedGenerationBumpsOnEachWrite();
extern bool test_CpuUpload_PlaybackFrameGenerationMonotonicAcrossPromotion();
// Shared layers on software decode: frame memory across a driver's removal (1amfwm7j9r8)
extern bool test_SharedPromotion_SecondaryIsAViewOfTheDriversPixels();
extern bool test_SharedPromotion_PromotedLayerOwnsTheFrameMemory();
extern bool test_SharedPromotion_OtherSecondariesKeepALivePicture();
extern bool test_SharedPromotion_ChainOfPromotions();
extern bool test_SharedPromotion_BackToBackRemovalsWithoutATick();
extern bool test_SharedPromotion_BeforeTheFirstFrame();
extern bool test_SharedPromotion_RemovingASecondaryChangesNothing();
extern bool test_CpuUpload_LayerIncarnationDistinguishesLayers();

extern bool test_Integration_LayerManagerWithMultipleLayers();
extern bool test_Integration_VideoLayerTimeScaling();
extern bool test_Integration_LayerProperties();
extern bool test_Integration_MIDISyncSource_DisplayLatencyAtomicity();
extern bool test_Integration_MIDISyncSource_GetDisplayLatencyMs();
extern bool test_Integration_FramerateConverter_DelegatesDisplayLatency();
extern bool test_Integration_FramerateConverter_SameRateFollowsTimeNotRawFrame();

// Cadence engine (plan 1amfwm7gpz7): fixture replays of the reference model + harness-only rows
extern bool test_Cadence_a_Exact_30at60_NoShortHolds();
extern bool test_Cadence_b_Exact_25at50_NoShortHolds();
extern bool test_Cadence_c_Bresenham_25at60_TwoThreeTwoThreeTwo();
extern bool test_Cadence_d_Bresenham_24at60_TwoThree();
extern bool test_Cadence_e_Bresenham_30at50_OneTwo();
extern bool test_Cadence_f_NearExact_2997at60_OneLongHoldPer500();
extern bool test_Cadence_g_StallCPU_30at60_OneEventNoLag();
extern bool test_Cadence_g2_StallGPU_30at60_WithinTwoHolds();
extern bool test_Cadence_g3_PrePollDelay_30at60_Clean();
extern bool test_Cadence_h_DriftFast100ppm_OneShortPerBeat();
extern bool test_Cadence_h2_DriftSlow100ppm_OneLongPerBeat();
extern bool test_Cadence_i_BackwardSnap11ms_NoReset();
extern bool test_Cadence_j_RelocationTwoFrames_Reanchors();
extern bool test_Cadence_k_Warmup_30at30_FirstHoldsCorrect();
extern bool test_Cadence_m_FastContent_60at5979_SkipsAtTheSnapBeat();
extern bool test_Cadence_n_StoppedClock_HoldsThenResumesInPhase();
extern bool test_Cadence_p_DropRegime_60at50_and_60at30();
extern bool test_Cadence_r_TickJumpAndInvalidTicks();
extern bool test_Cadence_v_DeferredShorten_30at50_NoSkip();
extern bool test_Cadence_x_LongHold_1at60_NoPairs();
extern bool test_Cadence_y_CorrInsideA_25at60_ThreeBecomesTwo();
extern bool test_Cadence_z_CorrInsideA_30at50_OneBecomesTwo();
extern bool test_Cadence_l_NoTick_FallsBackToLegacyPath();
extern bool test_Cadence_q_FrozenTick_WarnsAndFallsBack();
extern bool test_Cadence_t_BandStability_NoSpuriousCorrections();
extern bool test_Cadence_u_FourLayers_OneClockAdvance_IdenticalChoices();
extern bool test_EngineOffset_Split_ExactForEveryRate_OldFloorWasLate();
extern bool test_Cadence_Phase_EqualsShiftedClock_30at60();
extern bool test_Cadence_PhaseChange_ReanchorsUncounted();
extern bool test_Cadence_Phase_LegacyPath();
#ifdef HAVE_MTCRECEIVER
extern bool test_Integration_MIDISyncSource_NoJumpSnapBias();
extern bool test_Integration_MIDISyncSource_RateWindowImmuneToPollCadence();
#endif

extern bool test_MTCDecoder();

// Day alignment of engine layer offsets (1amfwm7fbqy, 24h MTC wrap)
extern bool test_DayAlign_FrameMsConversionAndSign();
extern bool test_DayAlign_KZeroIsByteIdentical();
extern bool test_DayAlign_TwelveHourTies();
extern bool test_DayAlign_LatchPendingLatestWinsAndClear();
extern bool test_DayAlign_UnresolvedWarningOncePerValue();
extern bool test_DayAlign_ImplausiblePosition();
extern bool test_DayAlign_LogLines();
extern bool test_DayAlign_Int64ExtremesNoOverflow();
#if defined(HAVE_MTCRECEIVER) && defined(MTCRECV_TESTING)
extern bool test_DayAlign_RealResolverWaitsForAuthoritativeHead();
extern bool test_DayAlign_LayerAfterRestartShowsTheRightFrame();
extern bool test_DayAlign_LayerAheadOfEngineShowsTheRightFrame();
extern bool test_DayAlign_LayerAlignedIsUnchanged();
extern bool test_DayAlign_LaterWriterReplacesPending();
extern bool test_DayAlign_NoReceiverDriverAppliesAsReceived();
extern bool test_DayAlign_ResolvedOnReceiptWhenAuthoritative();
extern bool test_DayAlign_PendingLayerStillPollsOncePerUpdate();
extern bool test_DayAlign_LoopLayerAtNonZeroK();
extern bool test_DayAlign_LayerInt64Extremes();
#endif

extern bool test_SMPTEUtils_Overflow24h();
extern bool test_LayerPathId_IntegerIds();
extern bool test_LayerPathId_UuidsAreNotIntegerIds();
extern bool test_LayerPathId_Malformed();

// ExitReporter tests (F1, 869en65tm) - most of these fork, because the paths
// under test are exit() and fatal signals.
extern bool test_ExitReporter_SilentBeforeRunning();
extern bool test_ExitReporter_CleanShutdownIsInfo();
extern bool test_ExitReporter_DirtyExitIsErrorWithCensus();
extern bool test_ExitReporter_PeaksSurviveClose();
extern bool test_ExitReporter_FatalSignalRecordAndReraise();
extern bool test_ExitReporter_ReportsOnlyOnce();
extern bool test_ExitReporter_CensusLine();

// RecoveryPolicy tests (G3, 869en65tm) - the arithmetic that bounds a fault
// run. Pure and thread-free; the hardware drill is the integration proof.
extern bool test_RecoveryPolicy_LimpingYieldsAccumulateToCap();
extern bool test_RecoveryPolicy_GoodRunResetsTheLadder();
extern bool test_RecoveryPolicy_JustBelowThresholdDoesNotDecay();
extern bool test_RecoveryPolicy_DeclarationConsumesNothing();
extern bool test_RecoveryPolicy_DecayRescuesAtTheCap();
extern bool test_RecoveryPolicy_OneWakeIsOneEpisode();
extern bool test_RecoveryPolicy_ZeroYieldFirstWakeAttempts();

// HangGuard tests (G12, 869en65tm) - the cap arithmetic, the two counters
// behind it, and the fail-closed rule that keeps a broken header from sailing
// past the boundary.
extern bool test_HangGuard_HdIsExemptAtTheBoundary();
extern bool test_HangGuard_UhdAndDciAreFourKClass();
extern bool test_HangGuard_MissingMetadataFailsClosed();
extern bool test_HangGuard_AboveEnvelopeIsFlaggedNotRefused();
extern bool test_HangGuard_AdmitsUpToCapThenRefuses();
extern bool test_HangGuard_ExemptSessionsAreNeverRefused();
extern bool test_HangGuard_MonitorOnlyProfileNeverRefuses();
extern bool test_HangGuard_DisarmStopsRefusalButKeepsCounting();
extern bool test_HangGuard_DefaultOffKeepsCapAndRefusesNothing();
extern bool test_HangGuard_RepeatedRevealDoesNotDoubleCount();
extern bool test_HangGuard_ReleaseIsIdempotentAndSafeWhenUnreserved();
extern bool test_HangGuard_RefusedRevealReservesNothing();
extern bool test_HangGuard_ArmedCountCountsOnceAndReleasesOnce();
extern bool test_HangGuard_ArmedCountIgnoresExemptLoads();
extern bool test_HangGuard_ArmedCountOverCapDoesNotRefuse();
extern bool test_HangGuard_AdvisoryLatchTracksTheCrossing();
extern bool test_HangGuard_NoAdvisoryWithoutACap();
extern bool test_HangGuard_MonitorStateCarriesBothCountsSeparately();
extern bool test_HangGuard_OnlyMeasuredProfilesAreArmed();
extern bool test_HangGuard_LegacyRamKeyedNamesAreAliases();
extern bool test_HangGuard_PicassoArmsIndependentlyOfRam();
extern bool test_HangGuard_DetectAlwaysYieldsAUsableProfile();
extern bool test_HangGuard_DeferredAdvisoryClearIsNotLost();
extern bool test_HangGuard_PollIsANoOpWhenTheLogIsCurrent();
extern bool test_HangGuard_TransferMovesTheSlotWithoutChangingCounts();
extern bool test_HangGuard_TransferFromUnreservedIsANoOp();

extern bool test_NdiPreview_LiveLayerPullsWithoutMtc();
extern bool test_NdiPreview_LivePullNeverBlocks();
extern bool test_NdiPreview_ReadLatestFrameZeroWaitIsNonBlocking();
extern bool test_NdiPreview_FileLayerUnchangedWithoutSync();
extern bool test_NdiPreview_AutoUnloadSkipsUnknownLength();
extern bool test_NdiPreview_FitOutputTest3Regions();

// Per-output color (programme phase 3)
extern bool test_CubeLut_ParsesHeaderAndData();
extern bool test_CubeLut_RedVariesFastest();
extern bool test_CubeLut_DomainMinMax();
extern bool test_CubeLut_InputRangeMapsToDomain();
extern bool test_CubeLut_RejectsDomainAndInputRangeDisagree();
extern bool test_CubeLut_RejectsDomainMaxNotAboveMin();
extern bool test_CubeLut_RejectsSizeOutOfRange();
extern bool test_CubeLut_RejectsShortOrLongData();
extern bool test_CubeLut_RejectsFourTokenLine();
extern bool test_CubeLut_Rejects1D();
extern bool test_CubeLut_RejectsUnknownKeyword();
extern bool test_CubeLut_RejectsNonFinite();
extern bool test_CubeLut_AcceptsBomTabsScientificCrlf();
extern bool test_CubeLut_ClampsOutOfRangeAndCounts();
extern bool test_CubeLut_RefusesNonRegularFile();
extern bool test_CubeLut_RejectsDotDotRelativePath();
extern bool test_CubeLut_SizeCap16MiB();
extern bool test_CubeLut_ParseTime65();
extern bool test_OutputColor_DefaultsAreIdentity();
extern bool test_OutputColor_ClampsMatchLayerHandlers();
extern bool test_OutputColor_HueFoldNeverLoops();
extern bool test_OutputColor_HueArgRefusesNonFinite();
extern bool test_OutputColor_HueArgRefusesUnparseable();
extern bool test_OutputColor_HueArgFoldsFinite();
extern bool test_OutputColor_HueArgMatchesTheOldLoop();
extern bool test_OutputColor_HueArgKeepsTheLoopsZeroSign();
extern bool test_OutputColor_FromCharsWholeToken();
extern bool test_OutputColor_ReferenceMatchesLayerSemantics();
extern bool test_OutputColor_LutCoordHalfTexel();
extern bool test_OutputBlitShader_ProgramATextUnchanged();
extern bool test_OutputBlitShader_ProgramBEmbedsSharedGlsl();
extern bool test_VideoShaders_ColorFunctionsPinned();
extern bool test_ColorMatrix_MatchesReference();
extern bool test_ColorMatrix_KnownValues();
extern bool test_ColorMatrix_IdentityIsIdentity();
extern bool test_ColorMatrix_HueZeroSkipsRotation();
extern bool test_ColorMatrix_ColumnMajor();
extern bool test_ColorGlsl_MultiplyOrder();
extern bool test_ColorGlsl_UniformNamesDeclared();
extern bool test_VideoShaders_ColorFragmentsUseMatrix();
extern bool test_OutputRegion_CopyCarriesLut();
extern bool test_DisplayConfig_ColorKeysRoundTrip();
extern bool test_DisplayConfig_PartialColorKeys();
extern bool test_DisplayConfig_ValueCrlfAndTrailingSpaceStripped();
extern bool test_DisplayConfig_BadColorValueIsLoudAndIgnored();
extern bool test_DisplayConfig_OutOfRangeClampedWithWarning();
extern bool test_DisplayConfig_NonFiniteRefused();
extern bool test_DisplayConfig_UnknownKeysStillIgnored();
extern bool test_DisplayConfig_SpacedKeyIsUnknown();
extern bool test_DisplayConfig_ColorWithAutoLayout();
extern bool test_DisplayConfig_ColorWithoutCanvasRegionWarns();
extern bool test_DisplayConfig_LutPathRules();
extern bool test_ShowLock_GateOnTempPath();
extern bool test_ShowLock_RefusalLineNamesBothCauses();
extern bool test_OutputColorCommands_ParsesAndClamps();
extern bool test_OutputColorCommands_RejectsPathsAndDotDot();
extern bool test_OutputColorCommands_PasteReadyLine();
extern bool test_OutputColorCommands_DumpAllowedUnderLock();
extern bool test_OutputColorCommands_LutNoneClearsOnlyLut();
extern bool test_OutputColorCommands_StatusToLogLine();
extern bool test_OutputList_ColorLineNeverMatchesRegionRegex();
extern bool test_NdiPreview_FitOutputNativeMatchesEngine();
extern bool test_NdiPreview_FitOutputNarrowCanvasAndFallback();
extern bool test_NdiPreview_FitOutputRefitsOnFormatChange();
extern bool test_NdiPreview_JournalContract();

extern bool test_NdiPreview_AddressForm();
extern bool test_NdiPreview_TransportDecision();
extern bool test_NdiPreview_JournalContractRelay();
extern bool test_NdiPreview_ExtraIps();
extern bool test_NdiPreview_JournalContractExtraIps();
extern bool test_ModeSelect_Refresh30On1080PicksNativeProgressiveNotInterlaced();
extern bool test_ModeSelect_ExplicitInterlacedMatchesFieldRate();
extern bool test_ModeSelect_ProgressiveWithinToleranceWinsClosest();
extern bool test_ModeSelect_NoProgressiveSizeFallsBackToInterlacedWithKind();
extern bool test_ModeSelect_NoRefreshPrefersPreferredProgressive();
extern bool test_ModeSelect_OutputInfoFindModePrefersProgressive();
extern bool test_ModeSelect_OfferedRatesAreProgressiveOnly();
extern bool test_ModeSelect_OfferedRatesSortedOnePerRate();
extern bool test_ModeSelect_PinNotHonouredWhenProgressiveRateDiffers();
extern bool test_ModeSelect_PinNotHonouredFollowsTheInterlacedRules();
extern bool test_ModeSelect_OutputInfoFindModeRefusesInterlacedWhenProgressiveExists();
extern bool test_ModeSelect_EqualDistanceKeepsTheFirstMode();
extern bool test_ModeSelect_OnlyInterlacedSizeUsesFieldRateWhenAskedInterlaced();
extern bool test_ModeSelect_ExplicitInterlacedWithoutSuchModeFallsToNativeProgressive();
extern bool test_ModeSelect_DisplayConfRefreshInterlacedSuffix();
extern bool test_OutputSnapshot_EncodePpmFlipsRowsAndDropsAlpha();
extern bool test_OutputSnapshot_RoundCoversEveryOutputOnce();
extern bool test_CadenceStats_AllowedHolds();
extern bool test_CadenceStats_Pulldown25at60_Clean();
extern bool test_CadenceStats_2997at30_InherentDoublesAreMinority();
extern bool test_CadenceStats_IrregularPairCountedOutsideA();
extern bool test_CadenceStats_MissedVsyncFromMscGap();
extern bool test_CadenceStats_WrapSkipBackDiscontinuity();
extern bool test_CadenceStats_PerOutputAndLayerRemoval();
#ifdef HAVE_CONTRACT_TESTS
extern bool test_Contract_ModeFromTimingAndIds();
extern bool test_Contract_HelloIgnoresVersion();
extern bool test_Contract_Errors();
extern bool test_Contract_HardwareShape();
extern bool test_Contract_GpuPciAddress();
extern bool test_Contract_StateBlendAsWritten();
extern bool test_Contract_DuplicateModesCollapse();
extern bool test_Contract_StateShowLock();
extern bool test_Contract_StateCarriesColor();
extern bool test_Contract_CachedHardwareMatches();
extern bool test_Contract_ServerRoundTripAndBindFailure();
extern bool test_Contract_ServerLifecycleStress();
extern bool test_Contract_OversizedRequestDoesNotKillServer();
extern bool test_Contract_PubEventsReachSubscriber();
#endif
extern bool test_PresentationTiming_CaptureDisabled_NoOp();
extern bool test_PresentationTiming_FifoPairing();
extern bool test_PresentationTiming_FifoPairing_UsesKernelUst();
extern bool test_PresentationTiming_DiscardPendingSubmit();
extern bool test_PresentationTiming_StatisticsMedianAndP95();
extern bool test_PresentationTiming_ResetClearsState();
extern bool test_PresentationTiming_ConcurrentSubmitFlip();
extern bool test_PresentationTiming_SkippedVsyncsFromMscDelta();
extern bool test_PresentationTiming_SustainedUnderrateDetected();
extern bool test_PresentationTiming_NoUnderrateAtFullRate();

using namespace videocomposer::test;

// Shared loop period + undecodable-timecode hold (869ejxng3 Phase B, section 4.4, D13)
extern bool test_LoopPeriod_SlackHoldAndCut();
extern bool test_LoopPeriod_TailHeldWithinBound();
extern bool test_LoopPeriod_TailNotDrawnBeyondBound();
extern bool test_LoopPeriod_FinitePassesEnd();
extern bool test_LoopPeriod_FractionalPassStart();
extern bool test_LoopPeriod_NegativeRegionHoldsFrameZero();
extern bool test_LoopPeriod_ShortPeriodCuts();
extern bool test_LoopPeriod_Int128NoOverflow();
extern bool test_LoopPeriod_HoldTailMaxIs500();
extern bool test_LoopPeriod_LayerTailBlankLifecycle();
extern bool test_LoopPeriod_LayerUsesEngineFrames();
extern bool test_LoopPeriod_LayerTwoIntsUsesOwnCount();
extern bool test_LoopPeriod_LayerNoPeriodWrapsOnTotalFrames();
extern bool test_LoopPeriod_FileInputRealFrames();
extern bool test_CapsFile_WrittenAndUnlinked();
extern bool test_Prime_LoaderPrimesFrameZeroPixels();
extern bool test_Prime_FirstFollowUpdateDoesNotSeek();
extern bool test_Prime_FailedPrimeResetsAndNextReadIsFrameZero();
extern bool test_Prime_IndexOnlyIsNotPrimed();
extern bool test_SoftwareDecode_ReadFrameDoesNotLeakPackets();
extern bool test_SwsColor_MatrixOfTheClip();  // 1amfwm7pwet
extern bool test_SwsColor_RangeOfTheClip();  // 1amfwm7pwet
extern bool test_SwsColor_SoftwareClipShowsItsColors();  // 1amfwm7pwet
extern bool test_DecodeQueue_GetFrameReportsReturnedFrame();
extern bool test_ExportedSurface_ClosesOwnedFds();  // 1amfwm7gq3x
extern bool test_ExportedSurface_LastCopyCloses();  // 1amfwm7gq3x
extern bool test_ExportedSurface_SkipsInvalidAndClamps();  // 1amfwm7gq3x
extern bool test_ExportedSurface_IsForChecksSurface();  // 1amfwm7gq3x
extern bool test_ExportQueue_BorrowSitesCarryTheExport();  // 1amfwm7gq3x
extern bool test_ExportQueue_ShiftsAndDedupKeepPairs();  // 1amfwm7gq3x
extern bool test_ExportQueue_MoveCarriesExport();  // 1amfwm7gq3x
extern bool test_ExportQueue_DecodePathsPairAndRelease();  // 1amfwm7gq3x
extern bool test_ExportQueue_UnexportedFramesStillPlay();  // 1amfwm7gq3x
extern bool test_ExportQueue_VaapiWarmUpAndDecodeThreadExport();  // 1amfwm7gq3x
extern bool test_VisibleAt_Onset_30at60();
extern bool test_VisibleAt_Onset_25at50();
extern bool test_VisibleAt_Onset_25at60();
extern bool test_VisibleAt_Onset_30at50();
extern bool test_VisibleAt_Onset_30at30();
extern bool test_VisibleAt_Onset_25at25();
extern bool test_VisibleAt_Onset_25at30();
extern bool test_VisibleAt_Onset_30at25();
extern bool test_VisibleAt_Onset_DelayedPollAfterLandedFlip();
extern bool test_VisibleAt_ClampParkedLayer_FirstFrameIsZero();
extern bool test_VisibleAt_WrapModeLayer_NoTailFlash();
extern bool test_VisibleAt_LoopPeriodLayer_RevealAtRawZero();
extern bool test_VisibleAt_DecodeMissAtOnset_WaitsForTheFrame();
extern bool test_VisibleAt_CancelBeforeOnset_NeverVisible();
extern bool test_VisibleAt_CancelAfterOnset_HiddenNextVsync();
extern bool test_VisibleAt_CancelNothingPending_Ignored();
extern bool test_VisibleAt_Visible1WhilePending_NoEarlyFlipNoAwaitingFrame();
extern bool test_VisibleAt_Visible1AfterReveal_NoChange();
extern bool test_VisibleAt_Visible0WhilePending_DropsTheGate();
extern bool test_VisibleAt_WithoutCommand_TodaysBehaviour();
extern bool test_VisibleAt_JournalContract();
extern bool test_VisibleAt_CapsToken();
extern bool test_VisibleAt_Onset_30p_OffsetResidues();
extern bool test_VisibleAt_HeldFrameOnMiss_DoesNotReveal();
extern bool test_VisibleAt_WarmRestart_HeldMissBeforeStart_ShowsFrameZero();
extern bool test_VisibleAt_HeldMiss_VisibleLayer_NextPollShowsChosenFrame();
extern bool test_VisibleAt_NoMiss_OneLoadPerFrameChange();
extern bool test_AsyncWait_RetryNeverWaits();
extern bool test_VisibleAt_SharedSecondary_DriverHold_DoesNotReveal();
extern bool test_VisibleAt_PendingNoMtcFollow_HealerFlips();
extern bool test_VisibleAt_PendingNoSyncFrame_HealerFlips();
extern bool test_VisibleAt_PendingTooLong_WarnsOnce();
extern bool test_VisibleAt_ContentFrameReadBeforeClamp();
extern bool test_VisibleAt_RevealedFlagClearedByLaterShow();
extern bool test_MtcHold_FrozenHeadNeverHolds();
extern bool test_MtcHold_RuleEdges();
#if defined(HAVE_MTCRECEIVER) && defined(MTCRECV_TESTING)
extern bool test_MtcHold_HealthyStreamNeverHolds();
extern bool test_MtcHold_DoubledQuarterFramesHoldThenRecover();
#endif

int main() {
    // The whole suite with the disk reserve on: VC_TEST_DISK_RESERVE=3 (1amfwm7q13a)
    if (const char* s = std::getenv("VC_TEST_DISK_RESERVE")) videocomposer::PacketReserve::setDefaultSeconds(std::atof(s));

    // Register all tests
    TestFramework::instance().addTest("LayerManager_AddLayer", test_LayerManager_AddLayer);
    TestFramework::instance().addTest("LayerManager_RemoveLayer", test_LayerManager_RemoveLayer);
    TestFramework::instance().addTest("LayerManager_ZOrder", test_LayerManager_ZOrder);
    TestFramework::instance().addTest("LayerManager_DuplicateLayer", test_LayerManager_DuplicateLayer);
    TestFramework::instance().addTest("LayerManager_Reorder", test_LayerManager_Reorder);
    TestFramework::instance().addTest("LayerManager_ResolveLiveCueId", test_LayerManager_ResolveLiveCueId);
    TestFramework::instance().addTest("LayerManager_ResolveAbsentDigitUuidIsNotAnIntegerId", test_LayerManager_ResolveAbsentDigitUuidIsNotAnIntegerId);
    TestFramework::instance().addTest("LayerManager_ResolveIntegerId", test_LayerManager_ResolveIntegerId);
    TestFramework::instance().addTest("LayerManager_ResolveMalformedOrMissing", test_LayerManager_ResolveMalformedOrMissing);
    TestFramework::instance().addTest("LayerManager_ResolveCueIdWinsOverIntegerId", test_LayerManager_ResolveCueIdWinsOverIntegerId);
    TestFramework::instance().addTest("LayerManager_ResolveAfterRemovalIsGone", test_LayerManager_ResolveAfterRemovalIsGone);
    
    TestFramework::instance().addTest("VideoLayer_PlayPause", test_VideoLayer_PlayPause);
    TestFramework::instance().addTest("VideoLayer_Seek", test_VideoLayer_Seek);
    TestFramework::instance().addTest("VideoLayer_TimeOffset", test_VideoLayer_TimeOffset);
    TestFramework::instance().addTest("VideoLayer_TimeScale", test_VideoLayer_TimeScale);
    TestFramework::instance().addTest("VideoLayer_Wraparound", test_VideoLayer_Wraparound);
    TestFramework::instance().addTest("VideoLayer_Reverse", test_VideoLayer_Reverse);
    TestFramework::instance().addTest("VideoLayer_SyncUpdate", test_VideoLayer_SyncUpdate);
    
    TestFramework::instance().addTest("ConfigurationManager_Defaults", test_ConfigurationManager_Defaults);
    TestFramework::instance().addTest("ConfigurationManager_SetGet", test_ConfigurationManager_SetGet);
    TestFramework::instance().addTest("ConfigurationManager_Override", test_ConfigurationManager_Override);
    TestFramework::instance().addTest("ConfigurationManager_NonExistent", test_ConfigurationManager_NonExistent);
    TestFramework::instance().addTest("DisplayBackend_SelectionIgnoresEnvironment", test_DisplayBackend_SelectionIgnoresEnvironment);
    TestFramework::instance().addTest("DisplayBackend_SelectionRejectsUnknownValues", test_DisplayBackend_SelectionRejectsUnknownValues);
    TestFramework::instance().addTest("DisplayBackend_ParserAcceptsValidForms", test_DisplayBackend_ParserAcceptsValidForms);
    TestFramework::instance().addTest("DisplayBackend_ParserRejectsBadValues", test_DisplayBackend_ParserRejectsBadValues);
    TestFramework::instance().addTest("DisplayBackend_ExplicitDesktopFailureTriesNothingElse", test_DisplayBackend_ExplicitDesktopFailureTriesNothingElse);
    TestFramework::instance().addTest("CanvasSize_AC1_EngineFixturesClassified", test_CanvasSize_AC1_EngineFixturesClassified);
    TestFramework::instance().addTest("CanvasSize_AC1_DeclaredEqualsEngineCanvas", test_CanvasSize_AC1_DeclaredEqualsEngineCanvas);
    TestFramework::instance().addTest("CanvasSize_AC1b_SpacesAroundEquals", test_CanvasSize_AC1b_SpacesAroundEquals);
    TestFramework::instance().addTest("CanvasSize_AC1b_ColonForEquals", test_CanvasSize_AC1b_ColonForEquals);
    TestFramework::instance().addTest("CanvasSize_AC1b_IndentedLineAfterRegion", test_CanvasSize_AC1b_IndentedLineAfterRegion);
    TestFramework::instance().addTest("CanvasSize_AC1b_TextAfterTheNumbers", test_CanvasSize_AC1b_TextAfterTheNumbers);
    TestFramework::instance().addTest("CanvasSize_AC1b_CommaAfterTheNumbers", test_CanvasSize_AC1b_CommaAfterTheNumbers);
    TestFramework::instance().addTest("CanvasSize_AC1b_RepeatedKey", test_CanvasSize_AC1b_RepeatedKey);
    TestFramework::instance().addTest("CanvasSize_AC1b_RepeatedSection", test_CanvasSize_AC1b_RepeatedSection);
    TestFramework::instance().addTest("CanvasSize_AC1b_CarriageReturn", test_CanvasSize_AC1b_CarriageReturn);
    TestFramework::instance().addTest("CanvasSize_AC1b_RegionUnderAnotherHeader", test_CanvasSize_AC1b_RegionUnderAnotherHeader);
    TestFramework::instance().addTest("CanvasSize_AC1b_ThirdReviewFile", test_CanvasSize_AC1b_ThirdReviewFile);
    TestFramework::instance().addTest("CanvasSize_AC2_NoneMissing", test_CanvasSize_AC2_NoneMissing);
    TestFramework::instance().addTest("CanvasSize_AC2_RightMostMissing", test_CanvasSize_AC2_RightMostMissing);
    TestFramework::instance().addTest("CanvasSize_AC2_TwoRightMostMissing", test_CanvasSize_AC2_TwoRightMostMissing);
    TestFramework::instance().addTest("CanvasSize_AC2_AllButTheFirstMissing", test_CanvasSize_AC2_AllButTheFirstMissing);
    TestFramework::instance().addTest("CanvasSize_AC2_LeftOneMissing", test_CanvasSize_AC2_LeftOneMissing);
    TestFramework::instance().addTest("CanvasSize_AC2_MiddleOneMissing", test_CanvasSize_AC2_MiddleOneMissing);
    TestFramework::instance().addTest("CanvasSize_AC2_Test3OriginalFile", test_CanvasSize_AC2_Test3OriginalFile);
    TestFramework::instance().addTest("CanvasSize_AC2_MissingOutputReportedW1", test_CanvasSize_AC2_MissingOutputReportedW1);
    TestFramework::instance().addTest("CanvasSize_AC3_AllDrivenIsTodaysCanvas", test_CanvasSize_AC3_AllDrivenIsTodaysCanvas);
    TestFramework::instance().addTest("CanvasSize_AC3_GeneratedFileSaysNothing", test_CanvasSize_AC3_GeneratedFileSaysNothing);
    TestFramework::instance().addTest("CanvasSize_AC3_DisabledWithoutRegionSaysNothing", test_CanvasSize_AC3_DisabledWithoutRegionSaysNothing);
    TestFramework::instance().addTest("CanvasSize_AC3c_LayoutGateKeepsTodaysCanvas", test_CanvasSize_AC3c_LayoutGateKeepsTodaysCanvas);
    TestFramework::instance().addTest("CanvasSize_AC3c_LayoutGateReportedW5", test_CanvasSize_AC3c_LayoutGateReportedW5);
    TestFramework::instance().addTest("CanvasSize_AC3d_ZeroWidthKeepsTodaysCanvas", test_CanvasSize_AC3d_ZeroWidthKeepsTodaysCanvas);
    TestFramework::instance().addTest("CanvasSize_AC3d_ZeroWidthReportedW3", test_CanvasSize_AC3d_ZeroWidthReportedW3);
    TestFramework::instance().addTest("CanvasSize_AC3d_CanvasSizeKeepsTodaysCanvas", test_CanvasSize_AC3d_CanvasSizeKeepsTodaysCanvas);
    TestFramework::instance().addTest("CanvasSize_AC3d_CanvasSizeReportedW4", test_CanvasSize_AC3d_CanvasSizeReportedW4);
    TestFramework::instance().addTest("CanvasSize_AC1b_NotPlainReportedW2", test_CanvasSize_AC1b_NotPlainReportedW2);
    TestFramework::instance().addTest("CanvasSize_AC11a_BeyondTheLimitNotAttempted", test_CanvasSize_AC11a_BeyondTheLimitNotAttempted);
    TestFramework::instance().addTest("CanvasSize_AC11b_FailedAttemptFallsBack", test_CanvasSize_AC11b_FailedAttemptFallsBack);
    TestFramework::instance().addTest("CanvasSize_AC11_NothingAllocatableIsNone", test_CanvasSize_AC11_NothingAllocatableIsNone);
    TestFramework::instance().addTest("CanvasSize_AC16_UnlistedConnectedGetsNoSurface", test_CanvasSize_AC16_UnlistedConnectedGetsNoSurface);
    TestFramework::instance().addTest("CanvasSize_AC16_UnlistedLargerOutputDoesNotGrowTheCanvas", test_CanvasSize_AC16_UnlistedLargerOutputDoesNotGrowTheCanvas);
    TestFramework::instance().addTest("CanvasSize_AC16_ExceptionDrivesUnlistedAsToday", test_CanvasSize_AC16_ExceptionDrivesUnlistedAsToday);
    TestFramework::instance().addTest("CanvasSize_AC16_ExceptionReportedError", test_CanvasSize_AC16_ExceptionReportedError);
    TestFramework::instance().addTest("CanvasSize_AC16_NotCustomKeepsUnlisted", test_CanvasSize_AC16_NotCustomKeepsUnlisted);
    TestFramework::instance().addTest("CanvasSize_AC16_DisabledStillNoSurface", test_CanvasSize_AC16_DisabledStillNoSurface);
    TestFramework::instance().addTest("CanvasSize_D6_UnusedCrtcSwitchedOff", test_CanvasSize_D6_UnusedCrtcSwitchedOff);
    TestFramework::instance().addTest("CanvasSize_D6_CrtcOfADrivenOutputLeftAlone", test_CanvasSize_D6_CrtcOfADrivenOutputLeftAlone);
    TestFramework::instance().addTest("CanvasSize_D6_NoCrtcNothingToDo", test_CanvasSize_D6_NoCrtcNothingToDo);
    TestFramework::instance().addTest("CanvasSize_D6_EachCrtcOnce", test_CanvasSize_D6_EachCrtcOnce);
    TestFramework::instance().addTest("CanvasSize_Review_SpaceAfterEqualsNotPlain", test_CanvasSize_Review_SpaceAfterEqualsNotPlain);
    TestFramework::instance().addTest("CanvasSize_Review_W3ForDrivenNonPlainSection", test_CanvasSize_Review_W3ForDrivenNonPlainSection);
    TestFramework::instance().addTest("CanvasSize_Review_UnreadableRegionW3SaysEngineUnknown", test_CanvasSize_Review_UnreadableRegionW3SaysEngineUnknown);
    TestFramework::instance().addTest("CanvasSize_Review_SpacedKeyNoW3", test_CanvasSize_Review_SpacedKeyNoW3);
    TestFramework::instance().addTest("CanvasSize_Review_W3FromTheVcsOwnReading", test_CanvasSize_Review_W3FromTheVcsOwnReading);
    TestFramework::instance().addTest("CanvasSize_Review_W3FromARegionUnderAnotherHeader", test_CanvasSize_Review_W3FromARegionUnderAnotherHeader);
    TestFramework::instance().addTest("CanvasSize_Review_TabAfterEqualsNotPlain", test_CanvasSize_Review_TabAfterEqualsNotPlain);
    TestFramework::instance().addTest("CpuUpload_a_NewIdentityUploadsThisDraw", test_CpuUpload_a_NewIdentityUploadsThisDraw);
    TestFramework::instance().addTest("CpuUpload_b_SameIdentitySkips", test_CpuUpload_b_SameIdentitySkips);
    TestFramework::instance().addTest("CpuUpload_c_TextureRecreationForcesUpload", test_CpuUpload_c_TextureRecreationForcesUpload);
    TestFramework::instance().addTest("CpuUpload_d_NewSourceForcesUpload", test_CpuUpload_d_NewSourceForcesUpload);
    TestFramework::instance().addTest("CpuUpload_d_PreparedPixelsForceUpload", test_CpuUpload_d_PreparedPixelsForceUpload);
    TestFramework::instance().addTest("CpuUpload_e_MapFailedDirectNotRecorded", test_CpuUpload_e_MapFailedDirectNotRecorded);
    TestFramework::instance().addTest("CpuUpload_e_UnmapFailedDirectNotRecorded", test_CpuUpload_e_UnmapFailedDirectNotRecorded);
    TestFramework::instance().addTest("CpuUpload_e_NoPboDirectIsRecorded", test_CpuUpload_e_NoPboDirectIsRecorded);
    TestFramework::instance().addTest("CpuUpload_f_WarningOncePerLayerPer10s", test_CpuUpload_f_WarningOncePerLayerPer10s);
    TestFramework::instance().addTest("CpuUpload_StatsLineEvery60s", test_CpuUpload_StatsLineEvery60s);
    TestFramework::instance().addTest("CpuUpload_PlaybackSourceGenerationBumpsOnSetInputSource", test_CpuUpload_PlaybackSourceGenerationBumpsOnSetInputSource);
    TestFramework::instance().addTest("CpuUpload_PlaybackFrameGenerationBumpsOnEachLoad", test_CpuUpload_PlaybackFrameGenerationBumpsOnEachLoad);
    TestFramework::instance().addTest("CpuUpload_PlaybackSharedSecondaryFollowsDriverCache", test_CpuUpload_PlaybackSharedSecondaryFollowsDriverCache);
    TestFramework::instance().addTest("CpuUpload_DisplayPreparedGenerationBumpsOnEachWrite", test_CpuUpload_DisplayPreparedGenerationBumpsOnEachWrite);
    TestFramework::instance().addTest("CpuUpload_PlaybackFrameGenerationMonotonicAcrossPromotion", test_CpuUpload_PlaybackFrameGenerationMonotonicAcrossPromotion);
    TestFramework::instance().addTest("SharedPromotion_SecondaryIsAViewOfTheDriversPixels", test_SharedPromotion_SecondaryIsAViewOfTheDriversPixels);
    TestFramework::instance().addTest("SharedPromotion_PromotedLayerOwnsTheFrameMemory", test_SharedPromotion_PromotedLayerOwnsTheFrameMemory);
    TestFramework::instance().addTest("SharedPromotion_OtherSecondariesKeepALivePicture", test_SharedPromotion_OtherSecondariesKeepALivePicture);
    TestFramework::instance().addTest("SharedPromotion_ChainOfPromotions", test_SharedPromotion_ChainOfPromotions);
    TestFramework::instance().addTest("SharedPromotion_BackToBackRemovalsWithoutATick", test_SharedPromotion_BackToBackRemovalsWithoutATick);
    TestFramework::instance().addTest("SharedPromotion_BeforeTheFirstFrame", test_SharedPromotion_BeforeTheFirstFrame);
    TestFramework::instance().addTest("SharedPromotion_RemovingASecondaryChangesNothing", test_SharedPromotion_RemovingASecondaryChangesNothing);
    TestFramework::instance().addTest("CpuUpload_LayerIncarnationDistinguishesLayers", test_CpuUpload_LayerIncarnationDistinguishesLayers);
    
    TestFramework::instance().addTest("Integration_LayerManagerWithMultipleLayers", test_Integration_LayerManagerWithMultipleLayers);
    TestFramework::instance().addTest("Integration_VideoLayerTimeScaling", test_Integration_VideoLayerTimeScaling);
    TestFramework::instance().addTest("Integration_LayerProperties", test_Integration_LayerProperties);
    TestFramework::instance().addTest("Integration_MIDISyncSource_DisplayLatencyAtomicity", test_Integration_MIDISyncSource_DisplayLatencyAtomicity);
    TestFramework::instance().addTest("Integration_MIDISyncSource_GetDisplayLatencyMs", test_Integration_MIDISyncSource_GetDisplayLatencyMs);
    TestFramework::instance().addTest("Integration_FramerateConverter_DelegatesDisplayLatency", test_Integration_FramerateConverter_DelegatesDisplayLatency);
    TestFramework::instance().addTest("Integration_FramerateConverter_SameRateFollowsTimeNotRawFrame", test_Integration_FramerateConverter_SameRateFollowsTimeNotRawFrame);
    TestFramework::instance().addTest("Cadence_a_Exact_30at60_NoShortHolds", test_Cadence_a_Exact_30at60_NoShortHolds);
    TestFramework::instance().addTest("Cadence_b_Exact_25at50_NoShortHolds", test_Cadence_b_Exact_25at50_NoShortHolds);
    TestFramework::instance().addTest("Cadence_c_Bresenham_25at60_TwoThreeTwoThreeTwo", test_Cadence_c_Bresenham_25at60_TwoThreeTwoThreeTwo);
    TestFramework::instance().addTest("Cadence_d_Bresenham_24at60_TwoThree", test_Cadence_d_Bresenham_24at60_TwoThree);
    TestFramework::instance().addTest("Cadence_e_Bresenham_30at50_OneTwo", test_Cadence_e_Bresenham_30at50_OneTwo);
    TestFramework::instance().addTest("Cadence_f_NearExact_2997at60_OneLongHoldPer500", test_Cadence_f_NearExact_2997at60_OneLongHoldPer500);
    TestFramework::instance().addTest("Cadence_g_StallCPU_30at60_OneEventNoLag", test_Cadence_g_StallCPU_30at60_OneEventNoLag);
    TestFramework::instance().addTest("Cadence_g2_StallGPU_30at60_WithinTwoHolds", test_Cadence_g2_StallGPU_30at60_WithinTwoHolds);
    TestFramework::instance().addTest("Cadence_g3_PrePollDelay_30at60_Clean", test_Cadence_g3_PrePollDelay_30at60_Clean);
    TestFramework::instance().addTest("Cadence_h_DriftFast100ppm_OneShortPerBeat", test_Cadence_h_DriftFast100ppm_OneShortPerBeat);
    TestFramework::instance().addTest("Cadence_h2_DriftSlow100ppm_OneLongPerBeat", test_Cadence_h2_DriftSlow100ppm_OneLongPerBeat);
    TestFramework::instance().addTest("Cadence_i_BackwardSnap11ms_NoReset", test_Cadence_i_BackwardSnap11ms_NoReset);
    TestFramework::instance().addTest("Cadence_j_RelocationTwoFrames_Reanchors", test_Cadence_j_RelocationTwoFrames_Reanchors);
    TestFramework::instance().addTest("Cadence_k_Warmup_30at30_FirstHoldsCorrect", test_Cadence_k_Warmup_30at30_FirstHoldsCorrect);
    TestFramework::instance().addTest("Cadence_m_FastContent_60at5979_SkipsAtTheSnapBeat", test_Cadence_m_FastContent_60at5979_SkipsAtTheSnapBeat);
    TestFramework::instance().addTest("Cadence_n_StoppedClock_HoldsThenResumesInPhase", test_Cadence_n_StoppedClock_HoldsThenResumesInPhase);
    TestFramework::instance().addTest("Cadence_p_DropRegime_60at50_and_60at30", test_Cadence_p_DropRegime_60at50_and_60at30);
    TestFramework::instance().addTest("Cadence_r_TickJumpAndInvalidTicks", test_Cadence_r_TickJumpAndInvalidTicks);
    TestFramework::instance().addTest("Cadence_v_DeferredShorten_30at50_NoSkip", test_Cadence_v_DeferredShorten_30at50_NoSkip);
    TestFramework::instance().addTest("Cadence_x_LongHold_1at60_NoPairs", test_Cadence_x_LongHold_1at60_NoPairs);
    TestFramework::instance().addTest("Cadence_y_CorrInsideA_25at60_ThreeBecomesTwo", test_Cadence_y_CorrInsideA_25at60_ThreeBecomesTwo);
    TestFramework::instance().addTest("Cadence_z_CorrInsideA_30at50_OneBecomesTwo", test_Cadence_z_CorrInsideA_30at50_OneBecomesTwo);
    TestFramework::instance().addTest("Cadence_l_NoTick_FallsBackToLegacyPath", test_Cadence_l_NoTick_FallsBackToLegacyPath);
    TestFramework::instance().addTest("Cadence_q_FrozenTick_WarnsAndFallsBack", test_Cadence_q_FrozenTick_WarnsAndFallsBack);
    TestFramework::instance().addTest("Cadence_t_BandStability_NoSpuriousCorrections", test_Cadence_t_BandStability_NoSpuriousCorrections);
    TestFramework::instance().addTest("Cadence_u_FourLayers_OneClockAdvance_IdenticalChoices", test_Cadence_u_FourLayers_OneClockAdvance_IdenticalChoices);
    TestFramework::instance().addTest("EngineOffset_Split_ExactForEveryRate_OldFloorWasLate", test_EngineOffset_Split_ExactForEveryRate_OldFloorWasLate);
    TestFramework::instance().addTest("Cadence_Phase_EqualsShiftedClock_30at60", test_Cadence_Phase_EqualsShiftedClock_30at60);
    TestFramework::instance().addTest("Cadence_PhaseChange_ReanchorsUncounted", test_Cadence_PhaseChange_ReanchorsUncounted);
    TestFramework::instance().addTest("Cadence_Phase_LegacyPath", test_Cadence_Phase_LegacyPath);
#ifdef HAVE_MTCRECEIVER
    TestFramework::instance().addTest("Integration_MIDISyncSource_NoJumpSnapBias", test_Integration_MIDISyncSource_NoJumpSnapBias);
    TestFramework::instance().addTest("Integration_MIDISyncSource_RateWindowImmuneToPollCadence", test_Integration_MIDISyncSource_RateWindowImmuneToPollCadence);
#endif

    TestFramework::instance().addTest("MTCDecoder", test_MTCDecoder);

    TestFramework::instance().addTest("DayAlign_FrameMsConversionAndSign", test_DayAlign_FrameMsConversionAndSign);
    TestFramework::instance().addTest("DayAlign_KZeroIsByteIdentical", test_DayAlign_KZeroIsByteIdentical);
    TestFramework::instance().addTest("DayAlign_TwelveHourTies", test_DayAlign_TwelveHourTies);
    TestFramework::instance().addTest("DayAlign_LatchPendingLatestWinsAndClear", test_DayAlign_LatchPendingLatestWinsAndClear);
    TestFramework::instance().addTest("DayAlign_UnresolvedWarningOncePerValue", test_DayAlign_UnresolvedWarningOncePerValue);
    TestFramework::instance().addTest("DayAlign_ImplausiblePosition", test_DayAlign_ImplausiblePosition);
    TestFramework::instance().addTest("DayAlign_LogLines", test_DayAlign_LogLines);
    TestFramework::instance().addTest("DayAlign_Int64ExtremesNoOverflow", test_DayAlign_Int64ExtremesNoOverflow);
#if defined(HAVE_MTCRECEIVER) && defined(MTCRECV_TESTING)
    TestFramework::instance().addTest("DayAlign_RealResolverWaitsForAuthoritativeHead", test_DayAlign_RealResolverWaitsForAuthoritativeHead);
    TestFramework::instance().addTest("DayAlign_LayerAfterRestartShowsTheRightFrame", test_DayAlign_LayerAfterRestartShowsTheRightFrame);
    TestFramework::instance().addTest("DayAlign_LayerAheadOfEngineShowsTheRightFrame", test_DayAlign_LayerAheadOfEngineShowsTheRightFrame);
    TestFramework::instance().addTest("DayAlign_LayerAlignedIsUnchanged", test_DayAlign_LayerAlignedIsUnchanged);
    TestFramework::instance().addTest("DayAlign_LaterWriterReplacesPending", test_DayAlign_LaterWriterReplacesPending);
    TestFramework::instance().addTest("DayAlign_NoReceiverDriverAppliesAsReceived", test_DayAlign_NoReceiverDriverAppliesAsReceived);
    TestFramework::instance().addTest("DayAlign_ResolvedOnReceiptWhenAuthoritative", test_DayAlign_ResolvedOnReceiptWhenAuthoritative);
    TestFramework::instance().addTest("DayAlign_PendingLayerStillPollsOncePerUpdate", test_DayAlign_PendingLayerStillPollsOncePerUpdate);
    TestFramework::instance().addTest("DayAlign_LoopLayerAtNonZeroK", test_DayAlign_LoopLayerAtNonZeroK);
    TestFramework::instance().addTest("DayAlign_LayerInt64Extremes", test_DayAlign_LayerInt64Extremes);
#endif
    TestFramework::instance().addTest("SMPTEUtils_Overflow24h", test_SMPTEUtils_Overflow24h);
    TestFramework::instance().addTest("LayerPathId_IntegerIds", test_LayerPathId_IntegerIds);
    TestFramework::instance().addTest("LayerPathId_UuidsAreNotIntegerIds", test_LayerPathId_UuidsAreNotIntegerIds);
    TestFramework::instance().addTest("LayerPathId_Malformed", test_LayerPathId_Malformed);

    TestFramework::instance().addTest("ExitReporter_SilentBeforeRunning", test_ExitReporter_SilentBeforeRunning);
    TestFramework::instance().addTest("ExitReporter_CleanShutdownIsInfo", test_ExitReporter_CleanShutdownIsInfo);
    TestFramework::instance().addTest("ExitReporter_DirtyExitIsErrorWithCensus", test_ExitReporter_DirtyExitIsErrorWithCensus);
    TestFramework::instance().addTest("ExitReporter_PeaksSurviveClose", test_ExitReporter_PeaksSurviveClose);
    TestFramework::instance().addTest("ExitReporter_FatalSignalRecordAndReraise", test_ExitReporter_FatalSignalRecordAndReraise);
    TestFramework::instance().addTest("ExitReporter_ReportsOnlyOnce", test_ExitReporter_ReportsOnlyOnce);
    TestFramework::instance().addTest("ExitReporter_CensusLine", test_ExitReporter_CensusLine);

    TestFramework::instance().addTest("RecoveryPolicy_LimpingYieldsAccumulateToCap", test_RecoveryPolicy_LimpingYieldsAccumulateToCap);
    TestFramework::instance().addTest("RecoveryPolicy_GoodRunResetsTheLadder", test_RecoveryPolicy_GoodRunResetsTheLadder);
    TestFramework::instance().addTest("RecoveryPolicy_JustBelowThresholdDoesNotDecay", test_RecoveryPolicy_JustBelowThresholdDoesNotDecay);
    TestFramework::instance().addTest("RecoveryPolicy_DeclarationConsumesNothing", test_RecoveryPolicy_DeclarationConsumesNothing);
    TestFramework::instance().addTest("RecoveryPolicy_DecayRescuesAtTheCap", test_RecoveryPolicy_DecayRescuesAtTheCap);
    TestFramework::instance().addTest("RecoveryPolicy_OneWakeIsOneEpisode", test_RecoveryPolicy_OneWakeIsOneEpisode);
    TestFramework::instance().addTest("RecoveryPolicy_ZeroYieldFirstWakeAttempts", test_RecoveryPolicy_ZeroYieldFirstWakeAttempts);

    TestFramework::instance().addTest("HangGuard_HdIsExemptAtTheBoundary", test_HangGuard_HdIsExemptAtTheBoundary);
    TestFramework::instance().addTest("HangGuard_UhdAndDciAreFourKClass", test_HangGuard_UhdAndDciAreFourKClass);
    TestFramework::instance().addTest("HangGuard_MissingMetadataFailsClosed", test_HangGuard_MissingMetadataFailsClosed);
    TestFramework::instance().addTest("HangGuard_AboveEnvelopeIsFlaggedNotRefused", test_HangGuard_AboveEnvelopeIsFlaggedNotRefused);
    TestFramework::instance().addTest("HangGuard_AdmitsUpToCapThenRefuses", test_HangGuard_AdmitsUpToCapThenRefuses);
    TestFramework::instance().addTest("HangGuard_ExemptSessionsAreNeverRefused", test_HangGuard_ExemptSessionsAreNeverRefused);
    TestFramework::instance().addTest("HangGuard_MonitorOnlyProfileNeverRefuses", test_HangGuard_MonitorOnlyProfileNeverRefuses);
    TestFramework::instance().addTest("HangGuard_DisarmStopsRefusalButKeepsCounting", test_HangGuard_DisarmStopsRefusalButKeepsCounting);
    TestFramework::instance().addTest("HangGuard_DefaultOffKeepsCapAndRefusesNothing", test_HangGuard_DefaultOffKeepsCapAndRefusesNothing);
    TestFramework::instance().addTest("HangGuard_RepeatedRevealDoesNotDoubleCount", test_HangGuard_RepeatedRevealDoesNotDoubleCount);
    TestFramework::instance().addTest("HangGuard_ReleaseIsIdempotentAndSafeWhenUnreserved", test_HangGuard_ReleaseIsIdempotentAndSafeWhenUnreserved);
    TestFramework::instance().addTest("HangGuard_RefusedRevealReservesNothing", test_HangGuard_RefusedRevealReservesNothing);
    TestFramework::instance().addTest("HangGuard_ArmedCountCountsOnceAndReleasesOnce", test_HangGuard_ArmedCountCountsOnceAndReleasesOnce);
    TestFramework::instance().addTest("HangGuard_ArmedCountIgnoresExemptLoads", test_HangGuard_ArmedCountIgnoresExemptLoads);
    TestFramework::instance().addTest("HangGuard_ArmedCountOverCapDoesNotRefuse", test_HangGuard_ArmedCountOverCapDoesNotRefuse);
    TestFramework::instance().addTest("HangGuard_AdvisoryLatchTracksTheCrossing", test_HangGuard_AdvisoryLatchTracksTheCrossing);
    TestFramework::instance().addTest("HangGuard_NoAdvisoryWithoutACap", test_HangGuard_NoAdvisoryWithoutACap);
    TestFramework::instance().addTest("HangGuard_MonitorStateCarriesBothCountsSeparately", test_HangGuard_MonitorStateCarriesBothCountsSeparately);
    TestFramework::instance().addTest("HangGuard_OnlyMeasuredProfilesAreArmed", test_HangGuard_OnlyMeasuredProfilesAreArmed);
    TestFramework::instance().addTest("HangGuard_LegacyRamKeyedNamesAreAliases", test_HangGuard_LegacyRamKeyedNamesAreAliases);
    TestFramework::instance().addTest("HangGuard_PicassoArmsIndependentlyOfRam", test_HangGuard_PicassoArmsIndependentlyOfRam);
    TestFramework::instance().addTest("HangGuard_DetectAlwaysYieldsAUsableProfile", test_HangGuard_DetectAlwaysYieldsAUsableProfile);
    TestFramework::instance().addTest("HangGuard_DeferredAdvisoryClearIsNotLost", test_HangGuard_DeferredAdvisoryClearIsNotLost);
    TestFramework::instance().addTest("HangGuard_PollIsANoOpWhenTheLogIsCurrent", test_HangGuard_PollIsANoOpWhenTheLogIsCurrent);
    TestFramework::instance().addTest("HangGuard_TransferMovesTheSlotWithoutChangingCounts", test_HangGuard_TransferMovesTheSlotWithoutChangingCounts);
    TestFramework::instance().addTest("HangGuard_TransferFromUnreservedIsANoOp", test_HangGuard_TransferFromUnreservedIsANoOp);

    TestFramework::instance().addTest("ModeSelect_Refresh30On1080PicksNativeProgressiveNotInterlaced", test_ModeSelect_Refresh30On1080PicksNativeProgressiveNotInterlaced);
    TestFramework::instance().addTest("ModeSelect_ExplicitInterlacedMatchesFieldRate", test_ModeSelect_ExplicitInterlacedMatchesFieldRate);
    TestFramework::instance().addTest("ModeSelect_ProgressiveWithinToleranceWinsClosest", test_ModeSelect_ProgressiveWithinToleranceWinsClosest);
    TestFramework::instance().addTest("ModeSelect_NoProgressiveSizeFallsBackToInterlacedWithKind", test_ModeSelect_NoProgressiveSizeFallsBackToInterlacedWithKind);
    TestFramework::instance().addTest("ModeSelect_NoRefreshPrefersPreferredProgressive", test_ModeSelect_NoRefreshPrefersPreferredProgressive);
    TestFramework::instance().addTest("ModeSelect_OutputInfoFindModePrefersProgressive", test_ModeSelect_OutputInfoFindModePrefersProgressive);
    TestFramework::instance().addTest("ModeSelect_OfferedRatesAreProgressiveOnly", test_ModeSelect_OfferedRatesAreProgressiveOnly);
    TestFramework::instance().addTest("ModeSelect_OfferedRatesSortedOnePerRate", test_ModeSelect_OfferedRatesSortedOnePerRate);
    TestFramework::instance().addTest("ModeSelect_PinNotHonouredWhenProgressiveRateDiffers", test_ModeSelect_PinNotHonouredWhenProgressiveRateDiffers);
    TestFramework::instance().addTest("ModeSelect_PinNotHonouredFollowsTheInterlacedRules", test_ModeSelect_PinNotHonouredFollowsTheInterlacedRules);
    TestFramework::instance().addTest("ModeSelect_OutputInfoFindModeRefusesInterlacedWhenProgressiveExists", test_ModeSelect_OutputInfoFindModeRefusesInterlacedWhenProgressiveExists);
    TestFramework::instance().addTest("ModeSelect_EqualDistanceKeepsTheFirstMode", test_ModeSelect_EqualDistanceKeepsTheFirstMode);
    TestFramework::instance().addTest("ModeSelect_OnlyInterlacedSizeUsesFieldRateWhenAskedInterlaced", test_ModeSelect_OnlyInterlacedSizeUsesFieldRateWhenAskedInterlaced);
    TestFramework::instance().addTest("ModeSelect_ExplicitInterlacedWithoutSuchModeFallsToNativeProgressive", test_ModeSelect_ExplicitInterlacedWithoutSuchModeFallsToNativeProgressive);
    TestFramework::instance().addTest("ModeSelect_DisplayConfRefreshInterlacedSuffix", test_ModeSelect_DisplayConfRefreshInterlacedSuffix);
    TestFramework::instance().addTest("OutputSnapshot_EncodePpmFlipsRowsAndDropsAlpha", test_OutputSnapshot_EncodePpmFlipsRowsAndDropsAlpha);
    TestFramework::instance().addTest("OutputSnapshot_RoundCoversEveryOutputOnce", test_OutputSnapshot_RoundCoversEveryOutputOnce);
    TestFramework::instance().addTest("CadenceStats_AllowedHolds", test_CadenceStats_AllowedHolds);
    TestFramework::instance().addTest("CadenceStats_Pulldown25at60_Clean", test_CadenceStats_Pulldown25at60_Clean);
    TestFramework::instance().addTest("CadenceStats_2997at30_InherentDoublesAreMinority", test_CadenceStats_2997at30_InherentDoublesAreMinority);
    TestFramework::instance().addTest("CadenceStats_IrregularPairCountedOutsideA", test_CadenceStats_IrregularPairCountedOutsideA);
    TestFramework::instance().addTest("CadenceStats_MissedVsyncFromMscGap", test_CadenceStats_MissedVsyncFromMscGap);
    TestFramework::instance().addTest("CadenceStats_WrapSkipBackDiscontinuity", test_CadenceStats_WrapSkipBackDiscontinuity);
    TestFramework::instance().addTest("CadenceStats_PerOutputAndLayerRemoval", test_CadenceStats_PerOutputAndLayerRemoval);
#ifdef HAVE_CONTRACT_TESTS
    TestFramework::instance().addTest("Contract_ModeFromTimingAndIds", test_Contract_ModeFromTimingAndIds);
    TestFramework::instance().addTest("Contract_HelloIgnoresVersion", test_Contract_HelloIgnoresVersion);
    TestFramework::instance().addTest("Contract_Errors", test_Contract_Errors);
    TestFramework::instance().addTest("Contract_HardwareShape", test_Contract_HardwareShape);
    TestFramework::instance().addTest("Contract_GpuPciAddress", test_Contract_GpuPciAddress);
    TestFramework::instance().addTest("Contract_StateBlendAsWritten", test_Contract_StateBlendAsWritten);
    TestFramework::instance().addTest("Contract_DuplicateModesCollapse", test_Contract_DuplicateModesCollapse);
    TestFramework::instance().addTest("Contract_StateShowLock", test_Contract_StateShowLock);
    TestFramework::instance().addTest("Contract_StateCarriesColor", test_Contract_StateCarriesColor);
    TestFramework::instance().addTest("Contract_CachedHardwareMatches", test_Contract_CachedHardwareMatches);
    TestFramework::instance().addTest("Contract_ServerRoundTripAndBindFailure", test_Contract_ServerRoundTripAndBindFailure);
    TestFramework::instance().addTest("Contract_ServerLifecycleStress", test_Contract_ServerLifecycleStress);
    TestFramework::instance().addTest("Contract_OversizedRequestDoesNotKillServer", test_Contract_OversizedRequestDoesNotKillServer);
    TestFramework::instance().addTest("Contract_PubEventsReachSubscriber", test_Contract_PubEventsReachSubscriber);
#endif
    TestFramework::instance().addTest("PresentationTiming_CaptureDisabled_NoOp", test_PresentationTiming_CaptureDisabled_NoOp);
    TestFramework::instance().addTest("PresentationTiming_FifoPairing", test_PresentationTiming_FifoPairing);
    TestFramework::instance().addTest("PresentationTiming_FifoPairing_UsesKernelUst", test_PresentationTiming_FifoPairing_UsesKernelUst);
    TestFramework::instance().addTest("PresentationTiming_DiscardPendingSubmit", test_PresentationTiming_DiscardPendingSubmit);
    TestFramework::instance().addTest("PresentationTiming_StatisticsMedianAndP95", test_PresentationTiming_StatisticsMedianAndP95);
    TestFramework::instance().addTest("PresentationTiming_ResetClearsState", test_PresentationTiming_ResetClearsState);
    TestFramework::instance().addTest("PresentationTiming_ConcurrentSubmitFlip", test_PresentationTiming_ConcurrentSubmitFlip);
    TestFramework::instance().addTest("PresentationTiming_SkippedVsyncsFromMscDelta", test_PresentationTiming_SkippedVsyncsFromMscDelta);
    TestFramework::instance().addTest("PresentationTiming_SustainedUnderrateDetected", test_PresentationTiming_SustainedUnderrateDetected);
    TestFramework::instance().addTest("PresentationTiming_NoUnderrateAtFullRate", test_PresentationTiming_NoUnderrateAtFullRate);

    TestFramework::instance().addTest("NdiPreview_LiveLayerPullsWithoutMtc", test_NdiPreview_LiveLayerPullsWithoutMtc);
    TestFramework::instance().addTest("NdiPreview_LivePullNeverBlocks", test_NdiPreview_LivePullNeverBlocks);
    TestFramework::instance().addTest("NdiPreview_ReadLatestFrameZeroWaitIsNonBlocking", test_NdiPreview_ReadLatestFrameZeroWaitIsNonBlocking);
    TestFramework::instance().addTest("NdiPreview_FileLayerUnchangedWithoutSync", test_NdiPreview_FileLayerUnchangedWithoutSync);
    TestFramework::instance().addTest("NdiPreview_AutoUnloadSkipsUnknownLength", test_NdiPreview_AutoUnloadSkipsUnknownLength);
    TestFramework::instance().addTest("NdiPreview_FitOutputTest3Regions", test_NdiPreview_FitOutputTest3Regions);
    TestFramework::instance().addTest("NdiPreview_FitOutputNativeMatchesEngine", test_NdiPreview_FitOutputNativeMatchesEngine);
    TestFramework::instance().addTest("NdiPreview_FitOutputNarrowCanvasAndFallback", test_NdiPreview_FitOutputNarrowCanvasAndFallback);
    TestFramework::instance().addTest("NdiPreview_FitOutputRefitsOnFormatChange", test_NdiPreview_FitOutputRefitsOnFormatChange);
    TestFramework::instance().addTest("NdiPreview_JournalContract", test_NdiPreview_JournalContract);

    TestFramework::instance().addTest("NdiPreview_AddressForm", test_NdiPreview_AddressForm);
    TestFramework::instance().addTest("NdiPreview_TransportDecision", test_NdiPreview_TransportDecision);
    TestFramework::instance().addTest("NdiPreview_JournalContractRelay", test_NdiPreview_JournalContractRelay);

    TestFramework::instance().addTest("CubeLut_ParsesHeaderAndData", test_CubeLut_ParsesHeaderAndData);
    TestFramework::instance().addTest("CubeLut_RedVariesFastest", test_CubeLut_RedVariesFastest);
    TestFramework::instance().addTest("CubeLut_DomainMinMax", test_CubeLut_DomainMinMax);
    TestFramework::instance().addTest("CubeLut_InputRangeMapsToDomain", test_CubeLut_InputRangeMapsToDomain);
    TestFramework::instance().addTest("CubeLut_RejectsDomainAndInputRangeDisagree", test_CubeLut_RejectsDomainAndInputRangeDisagree);
    TestFramework::instance().addTest("CubeLut_RejectsDomainMaxNotAboveMin", test_CubeLut_RejectsDomainMaxNotAboveMin);
    TestFramework::instance().addTest("CubeLut_RejectsSizeOutOfRange", test_CubeLut_RejectsSizeOutOfRange);
    TestFramework::instance().addTest("CubeLut_RejectsShortOrLongData", test_CubeLut_RejectsShortOrLongData);
    TestFramework::instance().addTest("CubeLut_RejectsFourTokenLine", test_CubeLut_RejectsFourTokenLine);
    TestFramework::instance().addTest("CubeLut_Rejects1D", test_CubeLut_Rejects1D);
    TestFramework::instance().addTest("CubeLut_RejectsUnknownKeyword", test_CubeLut_RejectsUnknownKeyword);
    TestFramework::instance().addTest("CubeLut_RejectsNonFinite", test_CubeLut_RejectsNonFinite);
    TestFramework::instance().addTest("CubeLut_AcceptsBomTabsScientificCrlf", test_CubeLut_AcceptsBomTabsScientificCrlf);
    TestFramework::instance().addTest("CubeLut_ClampsOutOfRangeAndCounts", test_CubeLut_ClampsOutOfRangeAndCounts);
    TestFramework::instance().addTest("CubeLut_RefusesNonRegularFile", test_CubeLut_RefusesNonRegularFile);
    TestFramework::instance().addTest("CubeLut_RejectsDotDotRelativePath", test_CubeLut_RejectsDotDotRelativePath);
    TestFramework::instance().addTest("CubeLut_SizeCap16MiB", test_CubeLut_SizeCap16MiB);
    TestFramework::instance().addTest("CubeLut_ParseTime65", test_CubeLut_ParseTime65);
    TestFramework::instance().addTest("OutputColor_DefaultsAreIdentity", test_OutputColor_DefaultsAreIdentity);
    TestFramework::instance().addTest("OutputColor_ClampsMatchLayerHandlers", test_OutputColor_ClampsMatchLayerHandlers);
    TestFramework::instance().addTest("OutputColor_HueFoldNeverLoops", test_OutputColor_HueFoldNeverLoops);
    TestFramework::instance().addTest("OutputColor_HueArgRefusesNonFinite", test_OutputColor_HueArgRefusesNonFinite);
    TestFramework::instance().addTest("OutputColor_HueArgRefusesUnparseable", test_OutputColor_HueArgRefusesUnparseable);
    TestFramework::instance().addTest("OutputColor_HueArgFoldsFinite", test_OutputColor_HueArgFoldsFinite);
    TestFramework::instance().addTest("OutputColor_HueArgMatchesTheOldLoop", test_OutputColor_HueArgMatchesTheOldLoop);
    TestFramework::instance().addTest("OutputColor_HueArgKeepsTheLoopsZeroSign", test_OutputColor_HueArgKeepsTheLoopsZeroSign);
    TestFramework::instance().addTest("OutputColor_FromCharsWholeToken", test_OutputColor_FromCharsWholeToken);
    TestFramework::instance().addTest("OutputColor_ReferenceMatchesLayerSemantics", test_OutputColor_ReferenceMatchesLayerSemantics);
    TestFramework::instance().addTest("OutputColor_LutCoordHalfTexel", test_OutputColor_LutCoordHalfTexel);
    TestFramework::instance().addTest("OutputBlitShader_ProgramATextUnchanged", test_OutputBlitShader_ProgramATextUnchanged);
    TestFramework::instance().addTest("OutputBlitShader_ProgramBEmbedsSharedGlsl", test_OutputBlitShader_ProgramBEmbedsSharedGlsl);
    TestFramework::instance().addTest("VideoShaders_ColorFunctionsPinned", test_VideoShaders_ColorFunctionsPinned);
    TestFramework::instance().addTest("ColorMatrix_MatchesReference", test_ColorMatrix_MatchesReference);
    TestFramework::instance().addTest("ColorMatrix_KnownValues", test_ColorMatrix_KnownValues);
    TestFramework::instance().addTest("ColorMatrix_IdentityIsIdentity", test_ColorMatrix_IdentityIsIdentity);
    TestFramework::instance().addTest("ColorMatrix_HueZeroSkipsRotation", test_ColorMatrix_HueZeroSkipsRotation);
    TestFramework::instance().addTest("ColorMatrix_ColumnMajor", test_ColorMatrix_ColumnMajor);
    TestFramework::instance().addTest("ColorGlsl_MultiplyOrder", test_ColorGlsl_MultiplyOrder);
    TestFramework::instance().addTest("ColorGlsl_UniformNamesDeclared", test_ColorGlsl_UniformNamesDeclared);
    TestFramework::instance().addTest("VideoShaders_ColorFragmentsUseMatrix", test_VideoShaders_ColorFragmentsUseMatrix);
    TestFramework::instance().addTest("OutputRegion_CopyCarriesLut", test_OutputRegion_CopyCarriesLut);
    TestFramework::instance().addTest("DisplayConfig_ColorKeysRoundTrip", test_DisplayConfig_ColorKeysRoundTrip);
    TestFramework::instance().addTest("DisplayConfig_PartialColorKeys", test_DisplayConfig_PartialColorKeys);
    TestFramework::instance().addTest("DisplayConfig_ValueCrlfAndTrailingSpaceStripped", test_DisplayConfig_ValueCrlfAndTrailingSpaceStripped);
    TestFramework::instance().addTest("DisplayConfig_BadColorValueIsLoudAndIgnored", test_DisplayConfig_BadColorValueIsLoudAndIgnored);
    TestFramework::instance().addTest("DisplayConfig_OutOfRangeClampedWithWarning", test_DisplayConfig_OutOfRangeClampedWithWarning);
    TestFramework::instance().addTest("DisplayConfig_NonFiniteRefused", test_DisplayConfig_NonFiniteRefused);
    TestFramework::instance().addTest("DisplayConfig_UnknownKeysStillIgnored", test_DisplayConfig_UnknownKeysStillIgnored);
    TestFramework::instance().addTest("DisplayConfig_SpacedKeyIsUnknown", test_DisplayConfig_SpacedKeyIsUnknown);
    TestFramework::instance().addTest("DisplayConfig_ColorWithAutoLayout", test_DisplayConfig_ColorWithAutoLayout);
    TestFramework::instance().addTest("DisplayConfig_ColorWithoutCanvasRegionWarns", test_DisplayConfig_ColorWithoutCanvasRegionWarns);
    TestFramework::instance().addTest("DisplayConfig_LutPathRules", test_DisplayConfig_LutPathRules);
    TestFramework::instance().addTest("ShowLock_GateOnTempPath", test_ShowLock_GateOnTempPath);
    TestFramework::instance().addTest("ShowLock_RefusalLineNamesBothCauses", test_ShowLock_RefusalLineNamesBothCauses);
    TestFramework::instance().addTest("OutputColorCommands_ParsesAndClamps", test_OutputColorCommands_ParsesAndClamps);
    TestFramework::instance().addTest("OutputColorCommands_RejectsPathsAndDotDot", test_OutputColorCommands_RejectsPathsAndDotDot);
    TestFramework::instance().addTest("OutputColorCommands_PasteReadyLine", test_OutputColorCommands_PasteReadyLine);
    TestFramework::instance().addTest("OutputColorCommands_DumpAllowedUnderLock", test_OutputColorCommands_DumpAllowedUnderLock);
    TestFramework::instance().addTest("OutputColorCommands_LutNoneClearsOnlyLut", test_OutputColorCommands_LutNoneClearsOnlyLut);
    TestFramework::instance().addTest("OutputColorCommands_StatusToLogLine", test_OutputColorCommands_StatusToLogLine);
    TestFramework::instance().addTest("OutputList_ColorLineNeverMatchesRegionRegex", test_OutputList_ColorLineNeverMatchesRegionRegex);
    TestFramework::instance().addTest("NdiPreview_ExtraIps", test_NdiPreview_ExtraIps);
    TestFramework::instance().addTest("NdiPreview_JournalContractExtraIps", test_NdiPreview_JournalContractExtraIps);
    TestFramework::instance().addTest("LoopPeriod_SlackHoldAndCut", test_LoopPeriod_SlackHoldAndCut);
    TestFramework::instance().addTest("LoopPeriod_TailHeldWithinBound", test_LoopPeriod_TailHeldWithinBound);
    TestFramework::instance().addTest("LoopPeriod_TailNotDrawnBeyondBound", test_LoopPeriod_TailNotDrawnBeyondBound);
    TestFramework::instance().addTest("LoopPeriod_FinitePassesEnd", test_LoopPeriod_FinitePassesEnd);
    TestFramework::instance().addTest("LoopPeriod_FractionalPassStart", test_LoopPeriod_FractionalPassStart);
    TestFramework::instance().addTest("LoopPeriod_NegativeRegionHoldsFrameZero", test_LoopPeriod_NegativeRegionHoldsFrameZero);
    TestFramework::instance().addTest("LoopPeriod_ShortPeriodCuts", test_LoopPeriod_ShortPeriodCuts);
    TestFramework::instance().addTest("LoopPeriod_Int128NoOverflow", test_LoopPeriod_Int128NoOverflow);
    TestFramework::instance().addTest("LoopPeriod_HoldTailMaxIs500", test_LoopPeriod_HoldTailMaxIs500);
    TestFramework::instance().addTest("LoopPeriod_LayerTailBlankLifecycle", test_LoopPeriod_LayerTailBlankLifecycle);
    TestFramework::instance().addTest("LoopPeriod_LayerUsesEngineFrames", test_LoopPeriod_LayerUsesEngineFrames);
    TestFramework::instance().addTest("LoopPeriod_LayerTwoIntsUsesOwnCount", test_LoopPeriod_LayerTwoIntsUsesOwnCount);
    TestFramework::instance().addTest("LoopPeriod_LayerNoPeriodWrapsOnTotalFrames", test_LoopPeriod_LayerNoPeriodWrapsOnTotalFrames);
    TestFramework::instance().addTest("LoopPeriod_FileInputRealFrames", test_LoopPeriod_FileInputRealFrames);
    TestFramework::instance().addTest("Prime_LoaderPrimesFrameZeroPixels", test_Prime_LoaderPrimesFrameZeroPixels);
    TestFramework::instance().addTest("Prime_FirstFollowUpdateDoesNotSeek", test_Prime_FirstFollowUpdateDoesNotSeek);
    TestFramework::instance().addTest("Prime_FailedPrimeResetsAndNextReadIsFrameZero", test_Prime_FailedPrimeResetsAndNextReadIsFrameZero);
    TestFramework::instance().addTest("Prime_IndexOnlyIsNotPrimed", test_Prime_IndexOnlyIsNotPrimed);
    TestFramework::instance().addTest("SoftwareDecode_ReadFrameDoesNotLeakPackets", test_SoftwareDecode_ReadFrameDoesNotLeakPackets);
    TestFramework::instance().addTest("SwsColor_MatrixOfTheClip", test_SwsColor_MatrixOfTheClip);
    TestFramework::instance().addTest("SwsColor_RangeOfTheClip", test_SwsColor_RangeOfTheClip);
    TestFramework::instance().addTest("SwsColor_SoftwareClipShowsItsColors", test_SwsColor_SoftwareClipShowsItsColors);
    TestFramework::instance().addTest("DecodeQueue_GetFrameReportsReturnedFrame", test_DecodeQueue_GetFrameReportsReturnedFrame);
    TestFramework::instance().addTest("ExportedSurface_ClosesOwnedFds", test_ExportedSurface_ClosesOwnedFds);
    TestFramework::instance().addTest("ExportedSurface_LastCopyCloses", test_ExportedSurface_LastCopyCloses);
    TestFramework::instance().addTest("ExportedSurface_SkipsInvalidAndClamps", test_ExportedSurface_SkipsInvalidAndClamps);
    TestFramework::instance().addTest("ExportedSurface_IsForChecksSurface", test_ExportedSurface_IsForChecksSurface);
    TestFramework::instance().addTest("ExportQueue_BorrowSitesCarryTheExport", test_ExportQueue_BorrowSitesCarryTheExport);
    TestFramework::instance().addTest("ExportQueue_ShiftsAndDedupKeepPairs", test_ExportQueue_ShiftsAndDedupKeepPairs);
    TestFramework::instance().addTest("ExportQueue_MoveCarriesExport", test_ExportQueue_MoveCarriesExport);
    TestFramework::instance().addTest("ExportQueue_DecodePathsPairAndRelease", test_ExportQueue_DecodePathsPairAndRelease);
    TestFramework::instance().addTest("ExportQueue_UnexportedFramesStillPlay", test_ExportQueue_UnexportedFramesStillPlay);
    TestFramework::instance().addTest("ExportQueue_VaapiWarmUpAndDecodeThreadExport", test_ExportQueue_VaapiWarmUpAndDecodeThreadExport);
    TestFramework::instance().addTest("CapsFile_WrittenAndUnlinked", test_CapsFile_WrittenAndUnlinked);
    TestFramework::instance().addTest("VisibleAt_Onset_30at60", test_VisibleAt_Onset_30at60);
    TestFramework::instance().addTest("VisibleAt_Onset_25at50", test_VisibleAt_Onset_25at50);
    TestFramework::instance().addTest("VisibleAt_Onset_25at60", test_VisibleAt_Onset_25at60);
    TestFramework::instance().addTest("VisibleAt_Onset_30at50", test_VisibleAt_Onset_30at50);
    TestFramework::instance().addTest("VisibleAt_Onset_30at30", test_VisibleAt_Onset_30at30);
    TestFramework::instance().addTest("VisibleAt_Onset_25at25", test_VisibleAt_Onset_25at25);
    TestFramework::instance().addTest("VisibleAt_Onset_25at30", test_VisibleAt_Onset_25at30);
    TestFramework::instance().addTest("VisibleAt_Onset_30at25", test_VisibleAt_Onset_30at25);
    TestFramework::instance().addTest("VisibleAt_Onset_DelayedPollAfterLandedFlip", test_VisibleAt_Onset_DelayedPollAfterLandedFlip);
    TestFramework::instance().addTest("VisibleAt_ClampParkedLayer_FirstFrameIsZero", test_VisibleAt_ClampParkedLayer_FirstFrameIsZero);
    TestFramework::instance().addTest("VisibleAt_WrapModeLayer_NoTailFlash", test_VisibleAt_WrapModeLayer_NoTailFlash);
    TestFramework::instance().addTest("VisibleAt_LoopPeriodLayer_RevealAtRawZero", test_VisibleAt_LoopPeriodLayer_RevealAtRawZero);
    TestFramework::instance().addTest("VisibleAt_DecodeMissAtOnset_WaitsForTheFrame", test_VisibleAt_DecodeMissAtOnset_WaitsForTheFrame);
    TestFramework::instance().addTest("VisibleAt_CancelBeforeOnset_NeverVisible", test_VisibleAt_CancelBeforeOnset_NeverVisible);
    TestFramework::instance().addTest("VisibleAt_CancelAfterOnset_HiddenNextVsync", test_VisibleAt_CancelAfterOnset_HiddenNextVsync);
    TestFramework::instance().addTest("VisibleAt_CancelNothingPending_Ignored", test_VisibleAt_CancelNothingPending_Ignored);
    TestFramework::instance().addTest("VisibleAt_Visible1WhilePending_NoEarlyFlipNoAwaitingFrame", test_VisibleAt_Visible1WhilePending_NoEarlyFlipNoAwaitingFrame);
    TestFramework::instance().addTest("VisibleAt_Visible1AfterReveal_NoChange", test_VisibleAt_Visible1AfterReveal_NoChange);
    TestFramework::instance().addTest("VisibleAt_Visible0WhilePending_DropsTheGate", test_VisibleAt_Visible0WhilePending_DropsTheGate);
    TestFramework::instance().addTest("VisibleAt_WithoutCommand_TodaysBehaviour", test_VisibleAt_WithoutCommand_TodaysBehaviour);
    TestFramework::instance().addTest("VisibleAt_JournalContract", test_VisibleAt_JournalContract);
    TestFramework::instance().addTest("VisibleAt_CapsToken", test_VisibleAt_CapsToken);
    TestFramework::instance().addTest("VisibleAt_Onset_30p_OffsetResidues", test_VisibleAt_Onset_30p_OffsetResidues);
    TestFramework::instance().addTest("VisibleAt_HeldFrameOnMiss_DoesNotReveal", test_VisibleAt_HeldFrameOnMiss_DoesNotReveal);
    TestFramework::instance().addTest("VisibleAt_WarmRestart_HeldMissBeforeStart_ShowsFrameZero", test_VisibleAt_WarmRestart_HeldMissBeforeStart_ShowsFrameZero);
    TestFramework::instance().addTest("VisibleAt_HeldMiss_VisibleLayer_NextPollShowsChosenFrame", test_VisibleAt_HeldMiss_VisibleLayer_NextPollShowsChosenFrame);
    TestFramework::instance().addTest("VisibleAt_NoMiss_OneLoadPerFrameChange", test_VisibleAt_NoMiss_OneLoadPerFrameChange);
    TestFramework::instance().addTest("AsyncWait_RetryNeverWaits", test_AsyncWait_RetryNeverWaits);
    TestFramework::instance().addTest("VisibleAt_SharedSecondary_DriverHold_DoesNotReveal", test_VisibleAt_SharedSecondary_DriverHold_DoesNotReveal);
    TestFramework::instance().addTest("VisibleAt_PendingNoMtcFollow_HealerFlips", test_VisibleAt_PendingNoMtcFollow_HealerFlips);
    TestFramework::instance().addTest("VisibleAt_PendingNoSyncFrame_HealerFlips", test_VisibleAt_PendingNoSyncFrame_HealerFlips);
    TestFramework::instance().addTest("VisibleAt_PendingTooLong_WarnsOnce", test_VisibleAt_PendingTooLong_WarnsOnce);
    TestFramework::instance().addTest("VisibleAt_ContentFrameReadBeforeClamp", test_VisibleAt_ContentFrameReadBeforeClamp);
    TestFramework::instance().addTest("VisibleAt_RevealedFlagClearedByLaterShow", test_VisibleAt_RevealedFlagClearedByLaterShow);
    TestFramework::instance().addTest("MtcHold_FrozenHeadNeverHolds", test_MtcHold_FrozenHeadNeverHolds);
    TestFramework::instance().addTest("MtcHold_RuleEdges", test_MtcHold_RuleEdges);
#if defined(HAVE_MTCRECEIVER) && defined(MTCRECV_TESTING)
    TestFramework::instance().addTest("MtcHold_HealthyStreamNeverHolds", test_MtcHold_HealthyStreamNeverHolds);
    TestFramework::instance().addTest("MtcHold_DoubledQuarterFramesHoldThenRecover", test_MtcHold_DoubledQuarterFramesHoldThenRecover);
#endif
    return TestFramework::instance().runAll();
}


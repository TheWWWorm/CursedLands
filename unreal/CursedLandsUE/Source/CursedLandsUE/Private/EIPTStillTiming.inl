 // Opt-in timing state. No screenshot/debug branch is entered in this mode.
 bool Timing=false,TimingInitialized=false,TimingMeasuring=false,TimingStreamStopped=false;
 TUniquePtr<FEIStreamAssetInventory> TimingStream;TUniquePtr<FTimingLogDevice> TimingLog;bool TimingLogRemoved=false;
 ei::bench_trace::Gate TimingTrace;ei::asset_readiness::StreamSnapshot TimingLastStream,TimingStartStream,TimingEndStream;
 uint64 TimingLastGTFrame=0,TimingEpoch=0,TimingDigest=0;bool TimingIdentity=false;
 double TimingQuerySeconds=0,TimingQueryMaxSeconds=0,TimingLastRtpsoSeen=0;uint64 TimingQueries=0;
 JObject TimingBefore=MakeShared<FJsonObject>(),TimingAfter=MakeShared<FJsonObject>();
 struct FTimingCvar{IConsoleVariable* Variable=nullptr;FString Value;uint32 Flags=0;};TArray<FTimingCvar> TimingCvars;
 bool TimingCpu()const{
#if CPUPROFILERTRACE_ENABLED
  return UE_TRACE_CHANNELEXPR_IS_ENABLED(CpuChannel);
#else
  return false;
#endif
 }
 FString TimingChannels()const{TStringBuilder<512> S;FTraceAuxiliary::GetActiveChannelsString(S);return FString(S.ToString());}
 bool TimingTraceOff()const{
  if(TimingCpu())return false;TArray<FString> Names;TimingChannels().ParseIntoArray(Names,TEXT(","),true);
  for(auto Name:Names){Name=Name.TrimStartAndEnd().ToLower();Name.RemoveFromEnd(TEXT("channel"));for(const TCHAR* Bad:{TEXT("cpu"),TEXT("gpu"),TEXT("frame"),TEXT("log"),TEXT("bookmark"),TEXT("screenshot"),TEXT("region")})if(Name==Bad)return false;}return true;
 }
 JObject TimingStreamJson(const ei::asset_readiness::StreamSnapshot& S){
  auto J=MakeShared<FJsonObject>();J->SetBoolField(TEXT("known"),S.known());J->SetBoolField(TEXT("idle"),S.idle());J->SetBoolField(TEXT("certified_empty"),S.certifiedEmpty());J->SetBoolField(TEXT("membership_known"),S.membershipKnown);J->SetBoolField(TEXT("states_known"),S.statesKnown);J->SetBoolField(TEXT("capped"),S.capped);J->SetNumberField(TEXT("frame"),double(S.frame));J->SetStringField(TEXT("epoch"),FString::Printf(TEXT("%llu"),(unsigned long long)S.epoch));J->SetStringField(TEXT("digest"),FString::Printf(TEXT("%llu"),(unsigned long long)S.digest));J->SetStringField(TEXT("reason"),UTF8_TO_TCHAR(S.reason));
  J->SetNumberField(TEXT("candidates"),S.candidates);J->SetNumberField(TEXT("streamable"),S.streamable);J->SetNumberField(TEXT("pending"),S.pending);J->SetNumberField(TEXT("slots"),S.slots);J->SetNumberField(TEXT("slot_cap"),S.slotCap);J->SetNumberField(TEXT("candidate_cap"),S.candidateCap);J->SetNumberField(TEXT("scans"),S.scans);J->SetNumberField(TEXT("samples"),S.samples);J->SetNumberField(TEXT("sample_us"),S.sampleUs);J->SetNumberField(TEXT("sample_total_us"),S.sampleTotalUs);J->SetNumberField(TEXT("sample_max_us"),S.sampleMaxUs);J->SetNumberField(TEXT("scan_max_us"),S.scanMaxUs);return J;
 }
 bool TimingFeatures(const FJsonObject& J){
  if(!Need(J.GetStringField(TEXT("rhi"))==TEXT("D3D12") && J.GetStringField(TEXT("adapter"))==TEXT("NVIDIA GeForce RTX 3090 Ti"),TEXT("timing requires actual physicalGPU1 RTX3090Ti D3D12")))return false;
  if(!Need(J.GetIntegerField(TEXT("lighting_mode_effective"))==3 && J.GetBoolField(TEXT("sampled_lighting_supported")) && J.GetBoolField(TEXT("dlss_supported")) && J.GetBoolField(TEXT("dlss_rr_supported")) && J.GetBoolField(TEXT("dlss_enabled")) && J.GetBoolField(TEXT("dlss_rr_enabled")) && J.GetIntegerField(TEXT("dlss_quality_effective"))==2 && J.GetBoolField(TEXT("path_preset_owned")),TEXT("timing actual PT/DLSSQuality/RR differs")))return false;
  if(!Need(J.GetIntegerField(TEXT("option_rtx_upscaling"))==2 && J.GetIntegerField(TEXT("option_pt_ray_reconstruction"))==1 && J.GetIntegerField(TEXT("path_preset_saved"))==1,TEXT("timing requires persisted Balanced/Quality/RR")))return false;
  return Need(J.GetBoolField(TEXT("world_time_fixed")) && FMath::Abs(J.GetNumberField(TEXT("world_hour"))-12.)<.001,TEXT("timing scene hour differs"));
 }
 bool TimingCameraContract(){
  FString Path,Text;TSharedPtr<FJsonObject> Contract;const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
  if(!Need(FParse::Value(FCommandLine::Get(),TEXT("EIPTStillContract="),Path) && FFileHelper::LoadFileToString(Text,*Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Contract) && Contract.IsValid() && Contract->TryGetArrayField(TEXT("captures"),Rows) && Rows && Rows->Num()>0,TEXT("timing measured camera contract unavailable")))return false;
  FString Template;if(!Need(Contract->TryGetStringField(TEXT("template"),Template) && Hero.IsValid() && Hero->SpawnRecord.Template==Template,TEXT("timing original hero template differs from pinned contract")))return false;
  const auto Row=(*Rows)[0]->AsObject();if(!Need(Row.IsValid(),TEXT("timing camera row unavailable")))return false;
  const auto ReadVector=[&](const TCHAR* Name,FVector& Out){const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;if(!Row->TryGetArrayField(Name,Values)||!Values||Values->Num()!=3)return false;double X=0,Y=0,Z=0;if(!(*Values)[0]->TryGetNumber(X)||!(*Values)[1]->TryGetNumber(Y)||!(*Values)[2]->TryGetNumber(Z)||!std::isfinite(X)||!std::isfinite(Y)||!std::isfinite(Z))return false;Out=FVector(X,Z,Y);return true;};
  FVector Eye,Right,Up,Back;double Width=0,Height=0,Fov=0;
  if(!Need(ReadVector(TEXT("eye"),Eye)&&ReadVector(TEXT("right"),Right)&&ReadVector(TEXT("up"),Up)&&ReadVector(TEXT("back"),Back)&&Row->TryGetNumberField(TEXT("width"),Width)&&Row->TryGetNumberField(TEXT("height"),Height)&&Row->TryGetNumberField(TEXT("hfov"),Fov),TEXT("timing measured camera row malformed")))return false;
  const auto T=Observer->GetActorTransform();const bool Same=Width==1920&&Height==1080&&T.GetLocation().Equals(Eye*100,.01)&&T.GetUnitAxis(EAxis::Y).Equals(Right,1.e-5)&&T.GetUnitAxis(EAxis::Z).Equals(Up,1.e-5)&&T.GetUnitAxis(EAxis::X).Equals(-Back,1.e-5)&&FMath::Abs(Observer->GetCameraComponent()->FieldOfView-Fov)<.001;
  Result->SetStringField(TEXT("timing_camera_contract"),Path);Result->SetBoolField(TEXT("timing_camera_contract_matches"),Same);return Need(Same,TEXT("actual normal camera differs from pinned measured contract"));
 }
 void TimingSceneFields(FJsonObject& J){int32 Units=0,Alive=0,OtherTicking=0;for(TActorIterator<AEIUnit> It(World.Get());It;++It){++Units;Alive+=It->IsAlive();OtherTicking+=*It!=Hero.Get()&&It->IsActorTickEnabled();}J.SetNumberField(TEXT("world_units"),Units);J.SetNumberField(TEXT("world_alive_units"),Alive);J.SetNumberField(TEXT("other_unit_actor_ticks_enabled"),OtherTicking);if(auto* Script=UEIScriptSubsystem::Get(World.Get())){J.SetNumberField(TEXT("vm_instances"),Script->Instances());J.SetBoolField(TEXT("vm_running"),Script->IsRunning());}J.SetBoolField(TEXT("selected_original_hero_held"),Frozen);J.SetBoolField(TEXT("other_units_modified_by_adapter"),false);}
 bool TimingConfiguration(){
  for(const auto& C:TimingCvars)if(!C.Variable || C.Variable->GetString()!=C.Value || uint32(C.Variable->GetFlags())!=C.Flags)return Need(false,TEXT("timing renderer CVar/priority changed"));
  return Need(!FScreenshotRequest::IsScreenshotRequested() && EIOptions::Get("rtx_upscaling")==2 && EIOptions::Get("pt_ray_reconstruction")==1 && EIOptions::Get("pt_mode")==1,TEXT("timing saved feature selection changed"));
 }
 bool TimingPose(){
  if(!Need(Hero.IsValid() && Hero->Figure && Observer.IsValid() && PC.IsValid(),TEXT("timing lifetime owner lost")))return false;
  if(!Need(Hero->GetActorTransform().Equals(HeroAt,.0001) && Hero->Figure->CurrentClip()==Clip && FMath::Abs(Hero->Figure->ClipTime()-ClipTime)<=.0001 && !Hero->IsActorTickEnabled() && !Hero->Figure->IsComponentTickEnabled(),TEXT("timing held original hero changed")))return false;
  if(!Need(PC->GetViewTarget()==Observer.Get() && !GetWorldPausedForTiming(),TEXT("timing camera/world pause changed")))return false;
  return true;
 }
 bool GetWorldPausedForTiming()const{return !World.IsValid() || World->IsPaused();}
 void StopTiming(){
  if(!Timing)return;TimingMeasuring=false;
  if(TimingLog){if(GLog)GLog->RemoveOutputDevice(TimingLog.Get());TimingLog.Reset();}TimingLogRemoved=true;
  {FScopeLock Guard(&Mailbox->Lock);Mailbox->Stopped=true;if(Mailbox->TimingBuffer)Mailbox->TimingBuffer->stop();}
  if(TimingStream){TimingStream->Stop();TimingStream.Reset();}TimingStreamStopped=true;
 }
 void SerializeTiming(){
  auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("schema"),1);J->SetStringField(TEXT("protocol"),TEXT("matched_still_submission_timing_v1"));J->SetStringField(TEXT("clock"),TEXT("FPlatformTime::Seconds at render-thread PostRenderView callback"));J->SetStringField(TEXT("scope"),TEXT("CPU render-view submission throughput with queue backpressure; not displayed-present timestamps or GPU execution cost"));
  J->SetStringField(TEXT("presentation_path_requested"),TEXT("normal_windowed_not_RenderOffscreen"));J->SetStringField(TEXT("input_resolution_scope"),TEXT("near-matched DLSS Quality: Godot1280x720; UE1280x720 or ceil-rounded1281x721, actual boundary dimensions retained; not equal pixel cost"));J->SetBoolField(TEXT("exact_clip_phase_across_fresh_startups_claimed"),false);J->SetBoolField(TEXT("actual_displayed_present_observed"),false);J->SetBoolField(TEXT("gpu_execution_time_observed"),false);J->SetBoolField(TEXT("image_readback_requested"),false);J->SetBoolField(TEXT("metadata_write_during_measurement"),false);J->SetBoolField(TEXT("feature_inventory_before_after_only"),true);J->SetBoolField(TEXT("runtime_cvar_options_guard_each_gt_frame"),true);J->SetBoolField(TEXT("rr_execution_per_frame_observed"),false);J->SetBoolField(TEXT("public_stream_listener_stopped"),TimingStreamStopped);
  J->SetStringField(TEXT("gt_query_cost_scope"),TEXT("ticker guard/readiness wall time across warmup and nonfinal measured ticks; no correction/subtraction from raw submission timestamps"));J->SetNumberField(TEXT("gt_query_wall_seconds"),TimingQuerySeconds);J->SetNumberField(TEXT("gt_query_max_wall_seconds"),TimingQueryMaxSeconds);J->SetNumberField(TEXT("gt_query_samples"),double(TimingQueries));J->SetObjectField(TEXT("before"),TimingBefore);J->SetObjectField(TEXT("after"),TimingAfter);J->SetObjectField(TEXT("stream_start"),TimingStreamJson(TimingStartStream));J->SetObjectField(TEXT("stream_end"),TimingStreamJson(TimingEndStream));
  J->SetNumberField(TEXT("trace_clean_warmup_seconds"),TimingTrace.completedWarmup);J->SetNumberField(TEXT("trace_ready_wall_s"),TimingTrace.readyWall);J->SetNumberField(TEXT("trace_start_gt_wall_s"),TimingTrace.startWall);J->SetNumberField(TEXT("trace_end_gt_wall_s"),TimingTrace.endWall);J->SetStringField(TEXT("trace_reason"),UTF8_TO_TCHAR(TimingTrace.reason));J->SetBoolField(TEXT("trace_valid"),TimingTrace.valid && TimingTrace.phase==ei::bench_trace::Phase::Complete);J->SetNumberField(TEXT("trace_resets"),TimingTrace.resets);J->SetStringField(TEXT("trace_channels_end"),TimingChannels());
  J->SetBoolField(TEXT("rtpso_log_listener_removed"),TimingLogRemoved);TArray<TSharedPtr<FJsonValue>> Raw;FScopeLock Guard(&Mailbox->Lock);J->SetNumberField(TEXT("rtpso_log_events_after_arm"),double(Mailbox->TimingRtpsoEvents));J->SetNumberField(TEXT("rtpso_log_events_outside_window"),double(Mailbox->TimingRtpsoOutsideEvents));J->SetNumberField(TEXT("rtpso_last_event_wall_s"),Mailbox->TimingRtpsoWall);J->SetBoolField(TEXT("global_rt_pso_queue_observed"),false);
  if(Mailbox->TimingViewRejected)J->SetObjectField(TEXT("rejected_render_view"),ViewJson(Mailbox->TimingRejectedView));
  if(Mailbox->TimingBuffer){const auto& B=*Mailbox->TimingBuffer;J->SetNumberField(TEXT("capacity"),B.raw.size());J->SetNumberField(TEXT("raw_count"),B.count);J->SetNumberField(TEXT("raw_interval_count"),B.count?B.count-1:0);J->SetStringField(TEXT("reason"),UTF8_TO_TCHAR(B.reason));J->SetBoolField(TEXT("complete"),B.complete());J->SetBoolField(TEXT("closed"),B.closed);J->SetNumberField(TEXT("duration_required_s"),B.duration);J->SetNumberField(TEXT("first_submission_s"),B.firstWall);J->SetNumberField(TEXT("last_submission_s"),B.lastWall);J->SetNumberField(TEXT("submission_span_s"),B.count>1?B.lastWall-B.firstWall:0);J->SetNumberField(TEXT("duplicate_frames"),double(B.duplicates));J->SetNumberField(TEXT("missing_frames"),double(B.gaps));J->SetNumberField(TEXT("backwards_frames"),double(B.backwards));J->SetNumberField(TEXT("overflow"),double(B.overflow));J->SetNumberField(TEXT("late_writes_rejected"),double(B.late));
   for(size_t I=0;I<B.count;++I){const auto& S=B.raw[I];auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("render_frame"),double(S.frame));if(std::isfinite(S.wall))R->SetNumberField(TEXT("wall_s"),S.wall);else R->SetField(TEXT("wall_s"),MakeShared<FJsonValueNull>());Raw.Add(MakeShared<FJsonValueObject>(R));}
   if(B.rejectedPresent){auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("render_frame"),double(B.rejected.frame));if(std::isfinite(B.rejected.wall))R->SetNumberField(TEXT("wall_s"),B.rejected.wall);J->SetObjectField(TEXT("overflow_submission"),R);}
  }
  J->SetNumberField(TEXT("rt_callback_wall_seconds"),Mailbox->TimingCallbackSeconds);J->SetNumberField(TEXT("rt_callback_max_wall_seconds"),Mailbox->TimingCallbackMaxSeconds);J->SetNumberField(TEXT("rt_callback_samples"),double(Mailbox->TimingCallbacks));J->SetArrayField(TEXT("raw_submissions"),Raw);Result->SetObjectField(TEXT("still_timing"),J);Result->SetStringField(TEXT("scope"),TEXT("single_actual_hero_controlled_still_submission_timing"));Result->SetBoolField(TEXT("performance_acceptance"),false);
 }
 bool TimingTick(double Now){
  const double QueryBegan=FPlatformTime::Seconds();
  if(!TimingInitialized){
   const auto V=ReadView();if(V.Sequence==0)return true;Result->SetObjectField(TEXT("timing_last_startup_view"),ViewJson(V));
   if(!Need(V.Rect.Width()==1920 && V.Rect.Height()==1080 && TimingQualityInput(V.InputRect) && !V.Buffer && !V.RTDebug,TEXT("timing actual display/input/debug view differs")))return Finish();
   FString Adapter;int32 GPU=-1;if(!Need(FParse::Value(FCommandLine::Get(),TEXT("graphicsadapter="),GPU) && GPU==1,TEXT("timing requires explicit graphicsadapter1")))return Finish();
   if(!Need(!FParse::Param(FCommandLine::Get(),TEXT("EINoAI")) && !FParse::Param(FCommandLine::Get(),TEXT("EINoScripts")) && !FParse::Param(FCommandLine::Get(),TEXT("EINoUnitFog")) && !FParse::Param(FCommandLine::Get(),TEXT("EINoGrass")) && !FParse::Param(FCommandLine::Get(),TEXT("EINoDetailedHeads")),TEXT("timing normal workload shortcut rejected")))return Finish();
   if(!Need(!FParse::Param(FCommandLine::Get(),TEXT("RenderOffscreen")),TEXT("timing requires normal windowed presentation path")))return Finish();
   if(!TimingCameraContract())return Finish();
   if(!Need(!FScreenshotRequest::IsScreenshotRequested(),TEXT("timing begins with pending screenshot")))return Finish();
   JObject Pose=MakeShared<FJsonObject>();if(!StablePose(&Pose))return Finish();TimingBefore->SetObjectField(TEXT("pose"),Pose);TimingBefore->SetObjectField(TEXT("final_view"),ViewJson(V));TimingBefore->SetObjectField(TEXT("camera_actor"),Transform(Observer->GetActorTransform()));Diagnostics(*TimingBefore,TEXT("timing-before-hold"));TimingSceneFields(*TimingBefore);if(!TimingFeatures(*TimingBefore))return Finish();
   for(const TCHAR* Name:{TEXT("r.SampledLighting.Direct"),TEXT("r.SampledLighting.Indirect"),TEXT("r.SampledLighting.Indirect.Mode"),TEXT("r.SampledLighting.Indirect.MaxBounces"),TEXT("r.SampledLighting.AccumulationMode"),TEXT("r.ScreenPercentage"),TEXT("r.VSync"),TEXT("t.MaxFPS"),TEXT("r.DynamicRes.OperationMode"),TEXT("t.IdleWhenNotForeground")}){auto* C=IConsoleManager::Get().FindConsoleVariable(Name);if(!Need(C!=nullptr,TEXT("timing renderer CVar missing")))return Finish();TimingCvars.Add({C,C->GetString(),uint32(C->GetFlags())});}
   if(!Need(TimingCvars[0].Variable->GetInt()==0 && TimingCvars[1].Variable->GetInt()==1 && TimingCvars[2].Variable->GetInt()==3 && TimingCvars[3].Variable->GetInt()==3 && TimingCvars[4].Variable->GetInt()==0 && TimingCvars[6].Variable->GetInt()==0 && TimingCvars[7].Variable->GetFloat()==0 && TimingCvars[8].Variable->GetInt()==0 && TimingCvars[9].Variable->GetInt()==0,TEXT("timing path settings/caps differ from two-continuation contract")))return Finish();
   if(!Need(GLog!=nullptr,TEXT("timing RTPSO log observation unavailable")))return Finish();TimingLog=MakeUnique<FTimingLogDevice>(Mailbox);GLog->AddOutputDevice(TimingLog.Get());
   TimingStream=MakeUnique<FEIStreamAssetInventory>();TimingTrace.configure(0,15,20,150,Now);TimingInitialized=true;
   Result->SetStringField(TEXT("scope"),TEXT("single_actual_hero_controlled_still_submission_timing"));Result->SetObjectField(TEXT("timing_before"),TimingBefore);Result->SetStringField(TEXT("status"),TEXT("timing_warming"));Write();return true;
  }
  if(!TimingPose() || !TimingConfiguration())return Finish();
  if(GFrameCounter==TimingLastGTFrame)return true;TimingLastGTFrame=GFrameCounter;
  const auto Observation=EIAssetReadiness::Observe();const auto Stream=TimingStream->Sample(Now,!TimingMeasuring);TimingLastStream=Stream;
  double RtpsoLast=0;{FScopeLock Guard(&Mailbox->Lock);RtpsoLast=Mailbox->TimingRtpsoWall;}const bool RtpsoStable=RtpsoLast==TimingLastRtpsoSeen;TimingLastRtpsoSeen=RtpsoLast;
  const bool Same=TimingIdentity && Stream.epoch==TimingEpoch && Stream.digest==TimingDigest && RtpsoStable;
  const bool Safe=Observation.Queues.observedQueuesIdle() && Stream.idle() && Same && TimingTraceOff();
  TimingIdentity=Stream.known();TimingEpoch=Stream.epoch;TimingDigest=Stream.digest;
  if(TimingMeasuring){
   if(!Need(Safe,TEXT("timing public streams/CPU queues/trace changed inside measured window")))return Finish();
   bool Complete=false,Valid=false;{FScopeLock Guard(&Mailbox->Lock);Complete=Mailbox->TimingBuffer->complete();Valid=Mailbox->TimingBuffer->phase!=ei::still_timing::Phase::Invalid;}
   if(!Need(Valid,TEXT("timing submission buffer rejected frame sequence/camera/capacity")))return Finish();
   TimingTrace.observe(Now,GFrameCounter,TimingCpu(),Safe);
   if(Complete){TimingMeasuring=false;TimingEndStream=Stream;TimingTrace.finish(Now,GFrameCounter,TimingCpu());if(!Need(TimingTrace.valid && TimingTrace.phase==ei::bench_trace::Phase::Complete,TEXT("timing trace lifetime/end invalid")))return Finish();
    JObject Pose=MakeShared<FJsonObject>();if(!StablePose(&Pose))return Finish();TimingAfter->SetObjectField(TEXT("pose"),Pose);TimingAfter->SetObjectField(TEXT("final_view"),ViewJson(ReadView()));TimingAfter->SetObjectField(TEXT("camera_actor"),Transform(Observer->GetActorTransform()));Diagnostics(*TimingAfter,TEXT("timing-after"));TimingSceneFields(*TimingAfter);if(!TimingFeatures(*TimingAfter))return Finish();return Finish();
   }
  }else{
   const auto Event=TimingTrace.observe(Now,GFrameCounter,TimingCpu(),Safe);
   if(Event==ei::bench_trace::Event::Abort){Need(false,TEXT("timing bounded trace/public-stream hold failed"));return Finish();}
   if(Event==ei::bench_trace::Event::NeedStatus){const bool Queried=GEngine && GEngine->Exec(World.Get(),TEXT("Trace.Status"));TimingTrace.confirmReady(Now,GFrameCounter,TimingCpu(),Queried && TimingTraceOff());}
   if(Event==ei::bench_trace::Event::Begin){const auto V=ReadView();if(!Need(V.Sequence>0 && V.PostObserved && V.Rect.Width()==1920 && V.Rect.Height()==1080 && TimingQualityInput(V.InputRect),TEXT("timing primary post-render view/input unavailable")))return Finish();
    TimingStartStream=Stream;FScopeLock Guard(&Mailbox->Lock);Mailbox->ExpectedView=V.ViewMatrix;Mailbox->ExpectedProjection=V.ProjectionNoAA;Mailbox->ExpectedEye=V.Eye;Mailbox->TimingBuffer->arm(20);TimingMeasuring=true;
   }
  }
  const double Cost=FPlatformTime::Seconds()-QueryBegan;TimingQuerySeconds+=Cost;TimingQueryMaxSeconds=FMath::Max(TimingQueryMaxSeconds,Cost);++TimingQueries;return true;
 }

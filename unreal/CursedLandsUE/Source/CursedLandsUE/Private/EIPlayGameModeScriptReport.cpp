// AEIPlayGameMode: the play log's script, weather, light and presentation fields.
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIVideoMemory.h"
#include "EIOptions.h"
#include "EISandStorm.h"
#include "Components/PointLightComponent.h"

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4883) // MSVC already skips optimizations for this opt-in smoke driver.
#endif
// WriteSmokeReport's fields of the script subsystem and what the scripts drive.
void AEIPlayGameMode::ScriptReportFields(const TSharedRef<FJsonObject>& J)
{
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		J->SetBoolField(TEXT("script_running"), Script->IsRunning());
		J->SetNumberField(TEXT("script_scripts"), Script->Scripts);
		J->SetNumberField(TEXT("script_parse_errors"), Script->ParseErrors);
		J->SetNumberField(TEXT("quest_levers_prepared"), Script->QuestLeversPrepared);
		J->SetNumberField(TEXT("quest_lever_checks_rearmed"), Script->QuestLeverChecksRearmed); J->SetNumberField(TEXT("quest_lever_checks_held"), Script->LeverChecksHeld());
		J->SetNumberField(TEXT("script_ticks"), Script->Ticks);
		J->SetNumberField(TEXT("script_thread_runs"), Script->Threads());
		J->SetNumberField(TEXT("script_triggers_fired"), Script->Triggers());
		J->SetNumberField(TEXT("script_spawned"), Script->Spawned());
		J->SetNumberField(TEXT("script_instances"), Script->Instances());
		J->SetNumberField(TEXT("script_vars"), Script->Vars().Num());
		J->SetNumberField(TEXT("script_var_changes"), Script->VarChanges);
		J->SetNumberField(TEXT("script_moves"), Script->Moves);
		J->SetNumberField(TEXT("script_rotations"), Script->Rotations);
		J->SetNumberField(TEXT("script_teleports"), Script->Teleports);
		J->SetNumberField(TEXT("script_idles"), Script->Idles);
		J->SetNumberField(TEXT("script_attacks"), Script->Attacks);
		J->SetNumberField(TEXT("script_kills"), Script->Kills);
		J->SetNumberField(TEXT("script_hides"), Script->Hides);
		J->SetNumberField(TEXT("script_removes"), Script->Removes);
		J->SetNumberField(TEXT("script_alarms_invoked"), Script->AlarmsInvoked);
		J->SetNumberField(TEXT("script_diplomacy_changes"), Script->DiplomacyChanges);
		J->SetNumberField(TEXT("world_hour"), Script->WorldHour);
		if (const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this); D && D->IsRunning())
		{
			auto Rgb = [](const ei::daylight::Rgb& C) { return FString::Printf(TEXT("%.0f %.0f %.0f"), C.r * 255.0f, C.g * 255.0f, C.b * 255.0f); };
			J->SetStringField(TEXT("daylight_zone"), FString::Printf(TEXT("%s %s %s%s"), UTF8_TO_TCHAR(D->Zone.id.c_str()), UTF8_TO_TCHAR(D->Zone.allod.c_str()),
				UTF8_TO_TCHAR(D->Zone.sky.c_str()), D->Zone.found ? TEXT("") : TEXT(" (not in map.txt)")));
			J->SetStringField(TEXT("daylight_lights"), D->bLightsFound ? D->LightsPath : TEXT("missing: ") + D->LightsPath);
			J->SetNumberField(TEXT("daylight_hour"), D->ShownHour);
			J->SetNumberField(TEXT("gfx_fog_start_m"), D->FogStartM);
			J->SetNumberField(TEXT("gfx_mist_density"), D->MistDensity);
			J->SetBoolField(TEXT("gfx_clouds"), D->bClouds);
			J->SetNumberField(TEXT("gfx_cloud_coverage"), D->CloudCoverage);
			J->SetStringField(TEXT("daylight_weather"), UTF8_TO_TCHAR(D->Zone.weather.c_str()));
			J->SetStringField(TEXT("daylight_zone_type"), UTF8_TO_TCHAR(D->Zone.type.c_str()));
			if (const AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr))
			{
				J->SetNumberField(TEXT("gfx_dof_factor"), Cam->DofFactor);
			}
			J->SetStringField(TEXT("daylight_sun"), Rgb(D->SunColor));
			J->SetStringField(TEXT("daylight_ambient"), Rgb(D->AmbientColor));
			J->SetNumberField(TEXT("daylight_storm"), D->AppliedStorm);  // AUD-ac192ee
			J->SetStringField(TEXT("daylight_sky"), Rgb(D->SkyColor));
			J->SetStringField(TEXT("daylight_sun_rotation"), FString::Printf(TEXT("pitch %.1f yaw %.1f"), D->SunRotation.Pitch, D->SunRotation.Yaw));
			J->SetNumberField(TEXT("daylight_sun_intensity"), D->SunIntensity);
			J->SetNumberField(TEXT("daylight_sky_light_scale"), D->SkyLightScale);
			J->SetNumberField(TEXT("daylight_fog_start_m"), D->FogStartM);
			J->SetNumberField(TEXT("daylight_fog_end_m"), D->FogEndM);
			J->SetNumberField(TEXT("daylight_fog_density"), D->FogDensity);
			J->SetStringField(TEXT("daylight_fog_colour"), FString::Printf(TEXT("%.3f %.3f %.3f"), D->FogColor[0], D->FogColor[1], D->FogColor[2]));
			J->SetNumberField(TEXT("daylight_applies"), D->Applies);
			J->SetNumberField(TEXT("daylight_sun_turns"), D->SunTurns);
			J->SetStringField(TEXT("daylight_sky_mode"), D->SkyMode);
			J->SetNumberField(TEXT("daylight_sky_captures"), D->SkyCaptures);
			J->SetNumberField(TEXT("daylight_sky_leaking"), D->AppliedSkyLeaking);
			J->SetNumberField(TEXT("daylight_disc_specular"), D->Disc.specularScale);
			J->SetNumberField(TEXT("daylight_disc_angle"), D->Disc.sourceAngle);
			if (const AEISkyDome* Dome = D->SkyDome.Get())
			{
				J->SetNumberField(TEXT("sky_dome_spin"), Dome->Spin);
				J->SetNumberField(TEXT("sky_dome_colour_updates"), Dome->ColourUpdates);
			}
		}
		if (Particles)
		{
			if (const AEIHeroLights* Hero = AEIHeroLights::Find(this))
			{
				J->SetNumberField(TEXT("gfx_hero_lights"), Hero->Shown());
				J->SetNumberField(TEXT("gfx_hero_lights_made"), Hero->Made);
				J->SetNumberField(TEXT("gfx_hero_light_intensity"), Hero->Intensity);
				J->SetNumberField(TEXT("gfx_hero_light_share"), Hero->Share);
				// GitHub #280: the colour and radius the lights and the land's pass light use, and a live light's reach.
				J->SetStringField(TEXT("gfx_hero_light_lamp"), FString::Printf(TEXT("%.0f,%.0f,%.0f %.1f"),
					Hero->HeroR * 255.0f, Hero->HeroG * 255.0f, Hero->HeroB * 255.0f, Hero->HeroRadius));
				J->SetNumberField(TEXT("gfx_hero_light_reach"), Hero->FirstReach());
			}
			J->SetNumberField(TEXT("fx_spawned"), Particles->Spawned);
			J->SetNumberField(TEXT("gfx_spell_lights"), Particles->SpellLights);
			J->SetNumberField(TEXT("gfx_spell_lights_peak"), Particles->PeakSpellLights);
			J->SetNumberField(TEXT("fx_spell_spawns"), SmokeSpellSpawns);
			J->SetNumberField(TEXT("fx_wisps"), Particles->NumWisps());
			J->SetNumberField(TEXT("fx_feet_updates"), Particles->FeetUpdates);
			J->SetNumberField(TEXT("shader_wait_ms"), ShaderWaitMs);
			if (const AEIGroundMarks* Marks = AEIGroundMarks::Find(this))
			{
				J->SetNumberField(TEXT("gfx_scorches"), Marks->Scorches);
				J->SetNumberField(TEXT("gfx_step_shakes"), Marks->StepShakes);
			}
			if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
			{
				if (const UEICameraShakeModifier* Shake = PC->PlayerCameraManager
					? Cast<UEICameraShakeModifier>(PC->PlayerCameraManager->FindCameraModifierByClass(UEICameraShakeModifier::StaticClass())) : nullptr)
				{
					J->SetNumberField(TEXT("gfx_camera_shakes"), Shake->Started);
					J->SetNumberField(TEXT("gfx_camera_shake_peak"), Shake->PeakLift);
				}
			}
			J->SetNumberField(TEXT("fx_ticks"), Particles->Ticks);
			J->SetNumberField(TEXT("fx_live_particles"), Particles->LiveParticles);
			J->SetNumberField(TEXT("fx_drawn_particles"), Particles->DrawnParticles);
			J->SetNumberField(TEXT("fx_drawn_effects"), Particles->DrawnEffects);
			int32 Sprays = 0;
			for (const AEIUnit* U : Units)
			{
				Sprays += U ? U->BloodSprays : 0;
			}
			J->SetNumberField(TEXT("fx_blood_sprays"), Sprays);
			J->SetNumberField(TEXT("gfx_heat_hazes"), Particles->NumHazes());
			if (const AEIGroundMarks* Marks = AEIGroundMarks::Find(this))
			{
				J->SetNumberField(TEXT("marks_splatters"), Marks->Splatters);
				J->SetNumberField(TEXT("marks_pools"), Marks->Pools);
				J->SetNumberField(TEXT("marks_live"), Marks->Live());
				J->SetNumberField(TEXT("marks_expired"), Marks->Expired);
				J->SetNumberField(TEXT("marks_steps"), Marks->Steps);
				J->SetNumberField(TEXT("marks_footprints"), Marks->Footprints);
				J->SetNumberField(TEXT("marks_clip_switches"), Marks->ClipSwitches);
				J->SetNumberField(TEXT("marks_phase_kept_switches"), Marks->PhaseKeptSwitches);
				J->SetNumberField(TEXT("marks_switch_steps"), Marks->SwitchSteps);
				J->SetNumberField(TEXT("marks_unplayed_steps"), Marks->UnplayedSteps);
				J->SetNumberField(TEXT("marks_gait_flips"), GaitFlips);
				{
					// GitHub #232: idle cycles that picked again, the changed picks, and the most idles one unit showed.
					int32 Repicks = 0, Changes = 0, Variety = 0;
					for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
					{
						Repicks += It->IdleRepicks;
						Changes += It->IdleChanges;
						Variety = FMath::Max(Variety, It->IdleClipsShown.Num());
					}
					J->SetNumberField(TEXT("idle_repicks"), Repicks);
					J->SetNumberField(TEXT("idle_changes"), Changes);
					J->SetNumberField(TEXT("idle_variety"), Variety);
				}
				J->SetNumberField(TEXT("marks_foot_top_dot"), Marks->FootTopSamples > 0 ? Marks->FootTopDot / float(Marks->FootTopSamples) : 0.0f);
				{
					FString Log;
					for (const auto& F : Marks->FootTopByWalker) Log += FString::Printf(TEXT("%s:%.3f:%d;"), *F.Key, F.Value.X / F.Value.Y, int32(F.Value.Y));
					J->SetStringField(TEXT("marks_foot_top_by_walker"), Log);
				}
				J->SetNumberField(TEXT("marks_foot_toe_render_dot"), Marks->FootTopSamples > 0 ? Marks->FootToeRenderDot / float(Marks->FootTopSamples) : 0.0f);
				J->SetNumberField(TEXT("marks_foot_right_render_dot"), Marks->FootTopSamples > 0 ? Marks->FootRightRenderDot / float(Marks->FootTopSamples) : 0.0f);
				J->SetNumberField(TEXT("marks_bloody_footprints"), Marks->BloodyFootprints);
				J->SetNumberField(TEXT("marks_airborne_steps"), Marks->Airborne);
				J->SetNumberField(TEXT("marks_unseen_frames"), Marks->Unseen);
				J->SetNumberField(TEXT("gfx_contact_shadows"), Marks->ContactShadows);
				J->SetNumberField(TEXT("marks_live_footprints"), Marks->LiveFootprints());
				J->SetStringField(TEXT("marks_last_footprint"), FString::Printf(TEXT("%.2f %.2f %.2f"), Marks->LastFootprint.X, Marks->LastFootprint.Y, Marks->LastFootprint.Z));
				TArray<FString> Clips;
				for (const TPair<FString, int32>& Entry : Marks->StepClips)
				{
					Clips.Add(FString::Printf(TEXT("%s=%d"), *Entry.Key, Entry.Value));
				}
				Clips.Sort();
				J->SetStringField(TEXT("marks_step_clips"), FString::Join(Clips, TEXT(" ")));
				// The hero's move clips: ADB length and step frames against the .anm length.
				UEIGameDataSubsystem* StepData = UEIGameDataSubsystem::Get(this);
				if (StepData && !Party.IsEmpty() && Party[0]->Figure)
				{
					TArray<FString> Moves;
					for (const TCHAR* Name : {TEXT("cwalk01"), TEXT("crun01")})
					{
						const ei::anim::AdbClip* Rec = StepData->AdbRecord(Party[0]->Figure->Template(), Name);
						const ei::AnimClip* Anm = StepData->Clip(Party[0]->Figure->Template(), Name);
						if (Rec)
						{
							Moves.Add(FString::Printf(TEXT("%s:act%u,frames%d,steps%d/%d/%d/%d,anm%.1f"), Name, Rec->action(), Rec->frames,
								Rec->steps[0], Rec->steps[1], Rec->steps[2], Rec->steps[3], Anm ? Anm->length * ei::anim::FPS : -1.0f));
						}
					}
					J->SetStringField(TEXT("marks_hero_move_steps"), FString::Join(Moves, TEXT(" ")));
				}
			}
		}
		if (const UEIWindSubsystem* Wind = UEIWindSubsystem::Get(this); Wind && Wind->IsRunning())
		{
			const ei::wind::Frame& F = Wind->Frame;
			J->SetStringField(TEXT("wind_state"), FString::Printf(TEXT("%.4f %.4f %.4f %.4f"), F.dirX, F.dirY, F.amplitude, F.gust));
			J->SetNumberField(TEXT("wind_seconds"), Wind->Seconds);
			J->SetNumberField(TEXT("wind_force"), Wind->Force);
			J->SetBoolField(TEXT("wind_sheltered"), Wind->bSheltered);
			J->SetNumberField(TEXT("wind_updates"), Wind->Updates);
			J->SetNumberField(TEXT("wind_rain"), Wind->Rain);
			J->SetNumberField(TEXT("wind_snow"), Wind->Snow);
			J->SetBoolField(TEXT("wind_collection"), Wind->bCollectionFound);
		}
		// CL-547: the desert's sand storm and the haze it lays on the fog.
		if (const AEISandStorm* Sand = AEISandStorm::Find(this))
		{
			J->SetBoolField(TEXT("sand_desert"), Sand->bDesert);
			J->SetNumberField(TEXT("sand_state"), Sand->State());
			J->SetNumberField(TEXT("sand_strength"), Sand->Strength());
			J->SetNumberField(TEXT("sand_shown"), Sand->ShownStrength());
			J->SetNumberField(TEXT("sand_streaks"), Sand->StreaksDrawn);
			J->SetNumberField(TEXT("sand_changes"), Sand->Changes);
			if (const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this))
			{
				J->SetNumberField(TEXT("sand_haze"), Day->AppliedSand);
				J->SetNumberField(TEXT("sand_fog_start_m"), Day->SandFogStartM);
			}
		}
		if (const AEIRainSnow* Rain = AEIRainSnow::Find(this))
		{
			J->SetNumberField(TEXT("weather_type"), Rain->Type);
			J->SetBoolField(TEXT("weather_game_zone"), Rain->bGameZone);
			J->SetNumberField(TEXT("weather_state"), Rain->State());
			J->SetNumberField(TEXT("weather_shown"), Rain->Shown());
			J->SetNumberField(TEXT("weather_density"), Rain->Density);
			J->SetNumberField(TEXT("weather_ticks"), Rain->Ticks);
			J->SetNumberField(TEXT("weather_changes"), Rain->Changes);
			J->SetNumberField(TEXT("weather_strikes"), Rain->Strikes);
			J->SetNumberField(TEXT("weather_strike_sounds"), Rain->StrikeSounds);
			J->SetNumberField(TEXT("weather_rain_loop_starts"), Rain->RainLoopStarts);
			J->SetBoolField(TEXT("weather_rain_loop_on"), Rain->RainLoopOn());
			J->SetBoolField(TEXT("weather_rain_loop_playing"), Rain->RainLoopPlaying());
			J->SetNumberField(TEXT("weather_rain_loop_volume"), Rain->RainLoopVolume);
			J->SetNumberField(TEXT("gfx_lightning_flashes"), Rain->Flashes);
			J->SetNumberField(TEXT("gfx_thunder_only"), Rain->ThunderOnly);
			J->SetNumberField(TEXT("gfx_sky_flash_peak"), Rain->PeakSkyFlash);
			J->SetNumberField(TEXT("gfx_flash_energy_peak"), Rain->PeakFlashEnergy);
			J->SetNumberField(TEXT("gfx_wetness"), Rain->Wetness);
			J->SetNumberField(TEXT("gfx_rain"), Rain->Rain);
			if (const AEILightning* Bolts = AEILightning::Get(GetWorld()))
			{
				J->SetBoolField(TEXT("gfx_lightning_tables"), Bolts->bTables);
				J->SetNumberField(TEXT("gfx_lightning_bolts"), Bolts->Created);
				J->SetNumberField(TEXT("gfx_lightning_frames"), Bolts->FramesDrawn);
				J->SetNumberField(TEXT("gfx_lightning_max_ribbons"), Bolts->MaxRibbons);
				J->SetNumberField(TEXT("gfx_lightning_max_glows"), Bolts->MaxGlows);
			}
		}
		J->SetNumberField(TEXT("gfx_torch_lights"), Map->NumTorchLights());
		J->SetNumberField(TEXT("gfx_torch_halos"), Map->TorchHalos);
		if (const UPointLightComponent* Fire = Map->FirstTorchLight())
		{
			// CL-123: the light the first fire casts (ei::lights::fireIlluminance with gfx_firelight on).
			J->SetBoolField(TEXT("gfx_torch_inverse_square"), Fire->bUseInverseSquaredFalloff != 0);
			J->SetBoolField(TEXT("gfx_torch_unitless"), Fire->IntensityUnits == ELightUnits::Unitless);
			J->SetNumberField(TEXT("gfx_torch_falloff"), Fire->LightFalloffExponent);
			J->SetNumberField(TEXT("gfx_torch_centre"), Fire->Intensity / FMath::Max(EIFullLight(), 1e-6f));
			J->SetNumberField(TEXT("gfx_torch_range_m"), Fire->AttenuationRadius / 100.0f);
			J->SetNumberField(TEXT("gfx_torch_source_m"), Fire->SourceRadius / 100.0f);
		}
		J->SetNumberField(TEXT("gfx_torches_under_lava"), Map->TorchesUnderLava);
		{
			// gfx_detailed_heads: units wearing their portrait face, and the first one.
			int32 Heads = 0;
			FString First;
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (It->Figure && It->Figure->HasDetailedHead())
				{
					First = First.IsEmpty() ? It->Figure->Template() : First;
					++Heads;
				}
			}
			J->SetNumberField(TEXT("gfx_detailed_heads"), Heads);
			if (const UEIGameDataSubsystem* GD = UEIGameDataSubsystem::Get(this))
			{
				J->SetNumberField(TEXT("gfx_unit_surfaces"), GD->SurfacedMaterials);
			}
			J->SetStringField(TEXT("gfx_detailed_heads_first"), First);
			const AEIUnit* Hero = MainHero(this);
			J->SetBoolField(TEXT("hero_detailed_head_lit"), Hero && Hero->Figure && Hero->Figure->DetailedHeadLit());
		}
		for (TActorIterator<AEIGrass> It(GetWorld()); It; ++It)
		{
			J->SetNumberField(TEXT("gfx_grass_chunks"), It->Chunks());
			J->SetNumberField(TEXT("gfx_grass_tufts"), It->Tufts);
			// CL-549: the zone's burns and the tufts they left out; the first burn's centre (EI m).
			J->SetNumberField(TEXT("gfx_grass_burns"), int32(It->BurnList().size()));
			J->SetNumberField(TEXT("gfx_grass_burnt_tufts"), It->BurntTufts);
			if (!It->BurnList().empty()) J->SetStringField(TEXT("gfx_grass_first_burn"), FString::Printf(TEXT("%.1f,%.1f"), It->BurnList()[0].x, It->BurnList()[0].y));
			J->SetNumberField(TEXT("gfx_grass_built"), It->ChunksBuilt);
			J->SetNumberField(TEXT("gfx_grass_near_chunks"), It->NearChunks);
			J->SetNumberField(TEXT("gfx_grass_under_scenery"), It->UnderScenery);
			J->SetNumberField(TEXT("gfx_grass_build_ms"), It->BuildMs);
			J->SetNumberField(TEXT("gfx_grass_pressure_updates"), It->PressureUpdates());
			J->SetNumberField(TEXT("gfx_grass_pressure_contacts"), It->PressureContacts());
			J->SetNumberField(TEXT("gfx_grass_pressure_cells"), It->PressureCells());
			J->SetNumberField(TEXT("gfx_far_grass_tiles"), It->FarTiles());
			J->SetNumberField(TEXT("gfx_far_grass_patches"), It->FarPatches);
			J->SetNumberField(TEXT("gfx_far_grass_built"), It->FarBuilt);
			J->SetNumberField(TEXT("gfx_far_grass_retired"), It->FarRetired);
			J->SetNumberField(TEXT("gfx_far_grass_wanted"), It->FarWanted);
			J->SetNumberField(TEXT("gfx_far_grass_coarse"), It->FarCoarse);
			J->SetNumberField(TEXT("gfx_far_grass_bias"), It->FarBias);
			J->SetNumberField(TEXT("gfx_far_grass_plans"), It->FarPlans);
			J->SetNumberField(TEXT("gfx_far_grass_build_ms"), It->FarBuildMs);
			J->SetNumberField(TEXT("gfx_far_grass_max_tile_ms"), It->FarMaxTileMs);
		}
		for (TActorIterator<AEIWaterMist> It(GetWorld()); It; ++It)
		{
			J->SetStringField(TEXT("gfx_mist_region"), It->Region);
			J->SetStringField(TEXT("gfx_mist_first"), FString::Printf(TEXT("%.1f,%.1f"), It->FirstSource.X, It->FirstSource.Y));
			J->SetNumberField(TEXT("gfx_mist_volumes"), It->Volumes());
			J->SetNumberField(TEXT("gfx_mist_cells_built"), It->CellsBuilt);
			J->SetNumberField(TEXT("gfx_mist_source_cells"), It->SourceCells);
			J->SetNumberField(TEXT("gfx_mist_source_texels"), It->SourceTexels);
			J->SetNumberField(TEXT("gfx_mist_updates"), It->Updates);
			J->SetNumberField(TEXT("gfx_mist_build_ms"), It->BuildMs);
			J->SetNumberField(TEXT("gfx_mist_rain"), It->Rain);
			J->SetNumberField(TEXT("gfx_mist_wetness"), It->Wetness);
			J->SetNumberField(TEXT("gfx_mist_water_weight"), It->WaterWeight);
			J->SetNumberField(TEXT("gfx_mist_swamp_weight"), It->SwampWeight);
		}
		for (TActorIterator<AEIAmbientLife> It(GetWorld()); It; ++It)
		{
			J->SetStringField(TEXT("gfx_ambient_context"), It->Context);
			J->SetStringField(TEXT("gfx_ambient_biome"), It->Biome);
			J->SetNumberField(TEXT("gfx_ambient_particles"), It->Particles);
			J->SetStringField(TEXT("gfx_ambient_kinds"), FString::Printf(TEXT("%d,%d,%d,%d,%d,%d,%d,%d"), It->Kinds[0], It->Kinds[1], It->Kinds[2], It->Kinds[3], It->Kinds[4], It->Kinds[5], It->Kinds[6], It->Kinds[7]));
			J->SetNumberField(TEXT("gfx_ambient_rebuilds"), It->Rebuilds);
			J->SetNumberField(TEXT("gfx_ambient_cells_built"), It->CellsBuilt);
			J->SetNumberField(TEXT("gfx_ambient_threats"), It->Threats);
			J->SetNumberField(TEXT("gfx_ambient_updates"), It->Updates);
			J->SetNumberField(TEXT("gfx_ambient_build_ms"), It->BuildMs);
			J->SetNumberField(TEXT("gfx_ambient_night"), It->Night);
			const ei::ambient::Life& Life = It->Wildlife();
			J->SetNumberField(TEXT("gfx_wildlife_shown"), It->Critters());
			J->SetNumberField(TEXT("gfx_wildlife_peak"), It->PeakCritters);
			J->SetNumberField(TEXT("gfx_wildlife_ground"), double(Life.ground()));
			J->SetNumberField(TEXT("gfx_wildlife_birds"), double(Life.birds()));
			J->SetNumberField(TEXT("gfx_wildlife_created"), Life.created);
			J->SetNumberField(TEXT("gfx_wildlife_removed"), Life.removed);
			J->SetNumberField(TEXT("gfx_wildlife_fled"), Life.fled);
			J->SetNumberField(TEXT("gfx_wildlife_ms"), It->LifeMs);
			// CL-546: the fish schools, the fish drawn, the schools admitted so far and the time their steps took.
			J->SetNumberField(TEXT("gfx_fish_schools"), double(It->Fish().schools.size()));
			J->SetNumberField(TEXT("gfx_fish_peak_schools"), It->PeakSchools);
			J->SetNumberField(TEXT("gfx_fish_shown"), It->FishShown);
			J->SetNumberField(TEXT("gfx_fish_admitted"), It->Fish().admitted);
			J->SetNumberField(TEXT("gfx_fish_ms"), It->FishMs);
			{
				int32 Scattered = 0;
				FString Kinds;  // CL-546 (Q-122): the kinds of the schools shown, e.g. "roach, rudd, pike"
				for (const auto& S : It->Fish().schools)
				{
					Scattered += S.mood != ei::fish::Mood::Calm;
					Kinds += (Kinds.IsEmpty() ? TEXT("") : TEXT(", ")) + FString(UTF8_TO_TCHAR(S.species.name));
				}
				J->SetNumberField(TEXT("gfx_fish_scattered"), Scattered);
				J->SetStringField(TEXT("gfx_fish_kinds"), Kinds);
				if (!It->Fish().schools.empty())
				{
					const auto& First = It->Fish().schools[0];
					J->SetStringField(TEXT("gfx_fish_first"), First.fish.empty() ? FString() : FString::Printf(TEXT("%.1f %.1f %.2f home %.1f %.1f"),
						First.fish[0].pos.x, First.fish[0].pos.y, First.fish[0].pos.z, First.home.x, First.home.y));
				}
				J->SetStringField(TEXT("gfx_fish_bounds"), It->FishBounds());
			}
			FString Seen;
			for (const auto& [Kind, Count] : It->SpeciesSeen)
			{
				Seen += FString::Printf(TEXT("%s%s=%d"), Seen.IsEmpty() ? TEXT("") : TEXT(","), *Kind, Count);
			}
			J->SetStringField(TEXT("gfx_wildlife_species"), Seen);
			J->SetStringField(TEXT("gfx_wildlife_first"), It->FirstFigure);
		}
		for (TActorIterator<AEIWaterfalls> It(GetWorld()); It; ++It)
		{
			J->SetNumberField(TEXT("gfx_waterfalls"), It->Falls);
			J->SetNumberField(TEXT("gfx_waterfall_candidates"), It->Candidates);
			J->SetNumberField(TEXT("gfx_waterfall_conflicts"), It->Conflicts);
			J->SetNumberField(TEXT("gfx_waterfall_shell_vertices"), It->ShellVertices);
			J->SetNumberField(TEXT("gfx_waterfall_sprites"), It->Sprites);
			J->SetNumberField(TEXT("gfx_waterfall_lip_sprites"), It->Roles[0]);
			J->SetNumberField(TEXT("gfx_waterfall_impact_sprites"), It->Roles[1]);
			J->SetNumberField(TEXT("gfx_waterfall_mist_sprites"), It->Roles[2]);
			J->SetNumberField(TEXT("gfx_waterfall_clock_updates"), It->ClockUpdates);
			J->SetNumberField(TEXT("gfx_waterfall_build_ms"), It->BuildMs);
			J->SetStringField(TEXT("gfx_waterfall_first"), FString::Printf(TEXT("%.2f,%.2f dir %.2f,%.2f drop %.2f width %.2f"),
				It->FirstLip.X, It->FirstLip.Y, It->FirstDirection.X, It->FirstDirection.Y, It->FirstDrop, It->FirstWidth));
		}
		if (const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this))
		{
			J->SetNumberField(TEXT("unit_fog_refreshes"), Fog->Refreshes);
			J->SetNumberField(TEXT("unit_fog_hidden"), Fog->Hidden);
			J->SetNumberField(TEXT("unit_fog_shown"), Fog->Shown);
			J->SetNumberField(TEXT("unit_fog_peak_hidden"), Fog->PeakHidden);
			J->SetNumberField(TEXT("unit_fog_peak_fading"), Fog->PeakFading);
			J->SetNumberField(TEXT("unit_fog_by_eye"), Fog->ByEye);
			J->SetNumberField(TEXT("unit_fog_by_body"), Fog->ByBody);
			J->SetNumberField(TEXT("unit_fog_by_life"), Fog->ByLife);
			J->SetNumberField(TEXT("unit_fog_noticed_far"), Fog->NoticedFar);
			J->SetNumberField(TEXT("unit_fog_noticed_far_peak"), Fog->PeakNoticedFar);
			J->SetStringField(TEXT("unit_fog_noticed_far_farthest"), Fog->FarthestNoticed);
			J->SetNumberField(TEXT("unit_fog_in_range"), Fog->InRange);
			J->SetNumberField(TEXT("unit_fog_range"), Fog->FirstRange);
			// Fogged living units still drawn: a frozen unit never ran the fade before SnapFogFade, so it stayed
			// whole and on the minimap. Units mid-fade count too, so compare with unit_fog_peak_fading.
			int32 FoggedDrawn = 0, FoggedFrozen = 0;
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (It->bFogged && It->IsAlive())
				{
					FoggedFrozen += It->bActivityFrozen ? 1 : 0;
					FoggedDrawn += !It->IsHidden() && It->bActivityFrozen ? 1 : 0;
				}
			}
			J->SetNumberField(TEXT("unit_fog_frozen"), FoggedFrozen);
			J->SetNumberField(TEXT("unit_fog_frozen_drawn"), FoggedDrawn);
		}
		J->SetNumberField(TEXT("gfx_torch_halo_night"), Map->HaloNight);
		J->SetNumberField(TEXT("gfx_profiled_materials"), Map->ProfiledMaterials);
		J->SetNumberField(TEXT("gfx_hd_textures"), Map->UpscaledTextures);
		// CL-545: the process's video memory against the system's budget for it.
		if (EIVideoMemory::FReading Vram; EIVideoMemory::Read(Vram))
		{
			J->SetNumberField(TEXT("vram_budget_mb"), Vram.BudgetMb);
			J->SetNumberField(TEXT("vram_usage_mb"), Vram.UsageMb);
			J->SetNumberField(TEXT("vram_steps"), EIVideoMemory::Steps());
			J->SetNumberField(TEXT("vram_notices"), EIVideoMemory::Notices());
			J->SetNumberField(TEXT("vram_shadow_cap"), EIVideoMemory::ShadowCap());
			J->SetBoolField(TEXT("vram_hd_allowed"), EIVideoMemory::HdTexturesAllowed());
			J->SetNumberField(TEXT("vram_saved_shadows"), EIOptions::Get("q_shadows"));
			J->SetNumberField(TEXT("vram_saved_hd"), EIOptions::Get("gfx_hd_textures"));
		}
		J->SetNumberField(TEXT("gfx_leaf_masks"), Map->LeafMasks);
		J->SetNumberField(TEXT("gfx_leaf_masks_built"), Map->LeafMasksBuilt);
		J->SetNumberField(TEXT("gfx_leaf_donor_pigments"), Map->DonorPigments);
		J->SetNumberField(TEXT("gfx_aligned_normals"), Map->Stats.FindRef(TEXT("aligned_normals")));
		J->SetNumberField(TEXT("gfx_soft_sectors"), Map->SoftSectorCount());
		J->SetNumberField(TEXT("gfx_soft_installed"), Map->SoftInstalledNow);
		J->SetNumberField(TEXT("gfx_soft_installed_peak"), Map->SoftInstalledPeak);
		J->SetNumberField(TEXT("gfx_soft_evicted"), Map->SoftEvicted);
		J->SetNumberField(TEXT("gfx_soft_patches"), Map->SoftPatches);
		J->SetNumberField(TEXT("gfx_soft_builds"), Map->SoftBuilds);
		J->SetNumberField(TEXT("gfx_soft_triangles"), Map->SoftTriangles);
		J->SetNumberField(TEXT("gfx_soft_build_ms"), Map->SoftBuildMs);
		J->SetNumberField(TEXT("gfx_soft_build_max_ms"), Map->SoftBuildMaxMs);
		J->SetNumberField(TEXT("gfx_soft_split_ms"), Map->SoftSplitMs);
		J->SetNumberField(TEXT("gfx_caustic_tiles"), Map->CausticTiles);
		J->SetNumberField(TEXT("gfx_caustic_sun"), Map->CausticSun);
		J->SetNumberField(TEXT("gfx_current_vertices"), Map->RunningVertices);
		J->SetNumberField(TEXT("gfx_lava_vertices"), Map->LavaVertices);
		J->SetNumberField(TEXT("gfx_swamp_vertices"), Map->SwampVertices);
		J->SetNumberField(TEXT("gfx_surf_vertices"), Map->SurfVertices);
		J->SetNumberField(TEXT("gfx_water_contacts"), Map->PeakWaterContacts);
		J->SetNumberField(TEXT("gfx_water_wave_steps"), Map->WaveField.stepsDone);
		J->SetNumberField(TEXT("gfx_water_wave_uploads"), Map->WaveUploads);
		J->SetNumberField(TEXT("gfx_water_wave_domains"), Map->WaveField.domainBuilds);
		float WavePeak = 0.0f, WaveTrail = 0.0f;
		for (size_t I = 0; I + 3 < Map->WaveField.state.size(); I += 4)
		{
			WavePeak = FMath::Max(WavePeak, FMath::Abs(Map->WaveField.state[I]));
			WaveTrail = FMath::Max(WaveTrail, Map->WaveField.state[I + 2]);
		}
		J->SetNumberField(TEXT("gfx_water_wave_peak"), WavePeak);
		J->SetNumberField(TEXT("gfx_water_wave_trail"), WaveTrail);
		UEILocalPlayer::ViewFields(GetWorld(), *J);  // GitHub #184: the far plane
		J->SetNumberField(TEXT("gfx_torches"), Map->TorchCount());  // GitHub #184: gfx_torch_glow
		{
			// GitHub #184: M_EIWater's WaterFx as the map set it; -1 when the material does not declare it (an
			// instance keeps any value it is given, so the material's own parameters are asked).
			float Fx = -1.0f;
			if (const UMaterialInstanceDynamic* Water = Map->GetWaterMaterial())
			{
				TArray<FMaterialParameterInfo> Infos;
				TArray<FGuid> Ids;
				Water->GetAllScalarParameterInfo(Infos, Ids);
				if (!Infos.ContainsByPredicate([](const FMaterialParameterInfo& I) { return I.Name == TEXT("WaterFx"); })
					|| !Water->GetScalarParameterValue(FMaterialParameterInfo(TEXT("WaterFx")), Fx))
				{
					Fx = -1.0f;
				}
			}
			J->SetNumberField(TEXT("gfx_water_fx_param"), Fx);
		}
		J->SetNumberField(TEXT("gfx_torch_scatter"), Map->TorchScatterMax());
		if (const AEIGroundMarks* G = AEIGroundMarks::Find(this))
		{
			J->SetNumberField(TEXT("gfx_snow_cells"), G->SnowCells);
			J->SetNumberField(TEXT("gfx_snow_stamps"), G->SnowStamps);
			J->SetNumberField(TEXT("gfx_snow_trails"), G->SnowTrails);
			J->SetBoolField(TEXT("gfx_snow_track"), G->HasSnowTrack());  // GitHub #167
			J->SetNumberField(TEXT("foot_length_min"), G->FootLengthMin < 1e8f ? G->FootLengthMin : -1.0f);  // GitHub #166
			J->SetNumberField(TEXT("foot_length_max"), G->FootLengthMax);
			{
				FString Log;
				for (const auto& F : G->FootLog)
				{
					Log += F.Key + TEXT(":");
					for (const int32 V : F.Value) Log += FString::Printf(TEXT("%d,"), V);
					Log += TEXT(";");
				}
				J->SetStringField(TEXT("foot_length_log"), Log);
			}
			J->SetNumberField(TEXT("footprints"), G->Footprints);
		}
		J->SetNumberField(TEXT("gfx_lava_cells"), Map->LavaCells);
		J->SetNumberField(TEXT("gfx_lava_scans"), Map->LavaScans);
		J->SetNumberField(TEXT("gfx_lava_lights"), Map->LavaLightsShown);
		J->SetNumberField(TEXT("gfx_lava_flat_lights"), Map->LavaFlatLights);
		J->SetNumberField(TEXT("gfx_lava_light_total"), Map->NumLavaLightComponents());
		if (Map->bWind || Map->bVertexWaves)
		{
			float WavesOn = 0.0f;
			if (const UMaterialInstanceDynamic* Water = Map->GetWaterMaterial()) Water->GetScalarParameterValue(FName(TEXT("Waves")), WavesOn);
			J->SetNumberField(TEXT("waves_on"), WavesOn);  // M_EIWater's Waves: the original vertex waves (GitHub #236)
			// GitHub #236: the animated liquid tiles, and whether M_EIWater declares and holds TileFrames.
			UTexture* Frames = nullptr;
			const bool bFramesParam = Map->GetWaterMaterial() && Map->GetWaterMaterial()->GetTextureParameterValue(FName(TEXT("TileFrames")), Frames);
			J->SetNumberField(TEXT("tile_anim_tiles"), int32(Map->TileAnim.cells.size()));
			J->SetNumberField(TEXT("tile_anim_steps"), Map->TileAnim.steps);
			J->SetNumberField(TEXT("tile_anim_moved"), Map->TileAnim.moved);
			J->SetNumberField(TEXT("tile_frame_uploads"), Map->TileFrameUploads);
			J->SetNumberField(TEXT("tile_frames_param"), !bFramesParam ? -1 : Frames && Frames->GetOutermost() == GetTransientPackage() ? 1 : 0);
			J->SetStringField(TEXT("smoke_focus"), SmokeFocus);
			J->SetNumberField(TEXT("waves_ticks"), Map->Waves.ticks);
			J->SetNumberField(TEXT("waves_phase"), Map->Waves.phase);
			J->SetNumberField(TEXT("waves_amplitude"), Map->Waves.amplitude);
			J->SetNumberField(TEXT("waves_updates"), Map->WaveUpdates);
		}
		TArray<TPair<FString, int32>> Unknown;
		for (const TPair<FString, int32>& Call : Script->UnknownCalls())
		{
			Unknown.Add(Call);
		}
		Unknown.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B) { return A.Value > B.Value; });
		TArray<FString> Text;
		for (const TPair<FString, int32>& Call : Unknown)
		{
			Text.Add(FString::Printf(TEXT("%s %d"), *Call.Key, Call.Value));
		}
		J->SetStringField(TEXT("script_unknown_calls"), FString::Join(Text, TEXT(", ")));
		auto Counts = [](const TMap<FString, int32>& In)
		{
			TArray<FString> Out;
			for (const TPair<FString, int32>& Entry : In)
			{
				Out.Add(FString::Printf(TEXT("%s %d"), *Entry.Key, Entry.Value));
			}
			return FString::Join(Out, TEXT(", "));
		};
		J->SetStringField(TEXT("script_fired"), Counts(Script->Fired()));
		J->SetStringField(TEXT("script_string_events"), Counts(Script->StringEvents));
		J->SetNumberField(TEXT("script_animations"), Script->Animations);
		J->SetNumberField(TEXT("script_motivation_changes"), Script->MotivationChanges);
		J->SetNumberField(TEXT("script_lights_made"), Script->LightsMade);
		J->SetNumberField(TEXT("script_lever_switches"), Script->LeverSwitches);
		J->SetNumberField(TEXT("script_science_sets"), Script->ScienceSets);
		J->SetNumberField(TEXT("script_items_given"), Script->ItemsGiven);
		J->SetNumberField(TEXT("script_money_given"), Script->MoneyGiven);
		J->SetNumberField(TEXT("script_quest_items_erased"), Script->QuestItemsErased);
		J->SetNumberField(TEXT("script_unit_quest_items_given"), Script->UnitQuestItemsGiven);
		J->SetNumberField(TEXT("script_unit_quest_items_removed"), Script->UnitQuestItemsRemoved);
		J->SetNumberField(TEXT("script_item_checks"), Script->ItemChecks);
		J->SetNumberField(TEXT("script_quests_completed"), Script->QuestsCompleted);
		J->SetNumberField(TEXT("script_quest_experience"), Script->QuestExperience);
		{
			const ei::play::JournalEntries E = Script->Journal();
			auto Titles = [Script](const std::vector<std::string>& Ids)
			{
				TArray<FString> Out;
				for (const std::string& Q : Ids)
				{
					Out.Add(FString::Printf(TEXT("%s: %s"), UTF8_TO_TCHAR(Q.c_str()), UTF8_TO_TCHAR(Script->QuestDoc(Q).title.c_str())));
				}
				return FString::Join(Out, TEXT(", "));
			};
			J->SetStringField(TEXT("journal_active"), Titles(E.active));
			J->SetStringField(TEXT("journal_done"), Titles(E.done));
			J->SetStringField(TEXT("journal_failed"), Titles(E.failed));
			J->SetNumberField(TEXT("journal_notes"), Script->JournalNotes);
			J->SetNumberField(TEXT("gfx_quest_birds"), Script->QuestBirds);
			J->SetNumberField(TEXT("quest_sounds"), Script->QuestSounds);
			J->SetStringField(TEXT("quest_sound_last"), Script->LastQuestSound);
			if (const AEIQuestLights* QuestLights = AEIQuestLights::Find(this))
			{
				J->SetNumberField(TEXT("gfx_quest_light_carriers"), QuestLights->Carriers());
				J->SetNumberField(TEXT("gfx_quest_lights"), QuestLights->Shown());
				J->SetNumberField(TEXT("gfx_quest_lights_made"), QuestLights->Made);
				J->SetNumberField(TEXT("gfx_quest_lights_removed"), QuestLights->Removed);
				J->SetNumberField(TEXT("gfx_quest_lit_units"), QuestLights->LitUnits());
				J->SetNumberField(TEXT("gfx_quest_lit_parts"), QuestLights->LitParts());
				J->SetNumberField(TEXT("gfx_quest_light_intensity"), QuestLights->Intensity);
				J->SetStringField(TEXT("gfx_quest_light_first"), QuestLights->FirstInfo);
				J->SetStringField(TEXT("gfx_quest_light_state"), QuestLights->FirstLightState());
			}
			if (const AEIQuestBird* Bird = AEIQuestBird::Find(this))
			{
				J->SetBoolField(TEXT("gfx_quest_bird_figure"), Bird->bFigure);
				J->SetBoolField(TEXT("gfx_quest_bird_prepared"), Bird->bPrepared);
				J->SetBoolField(TEXT("gfx_quest_bird_flying"), Bird->IsFlying());
				J->SetNumberField(TEXT("gfx_quest_bird_visits"), Bird->Visits);
				J->SetNumberField(TEXT("gfx_quest_bird_phases"), Bird->PhaseMask);
				J->SetNumberField(TEXT("gfx_quest_bird_frames"), Bird->Frames);
				J->SetNumberField(TEXT("gfx_quest_bird_departures"), Bird->Departures);
				J->SetNumberField(TEXT("gfx_quest_bird_nearest_m"), Bird->NearestHero);
				J->SetNumberField(TEXT("gfx_quest_bird_swarm_peak"), Bird->PeakSwarm);
				J->SetNumberField(TEXT("gfx_quest_bird_swarm_left"), Bird->SwarmLeft());
			}
			J->SetStringField(TEXT("journal_note_lines"), FString::Join(Script->JournalNoteLines, TEXT(" | ")));
			if (const AEIHUD* Hud = GetWorld()->GetFirstPlayerController() ? Cast<AEIHUD>(GetWorld()->GetFirstPlayerController()->GetHUD()) : nullptr)
			{
				J->SetBoolField(TEXT("journal_open"), Hud->IsJournalOpen());
				J->SetNumberField(TEXT("journal_lines_drawn"), Hud->JournalLinesDrawn);
				J->SetNumberField(TEXT("journal_lines_cut"), Hud->JournalLinesCut);
				J->SetNumberField(TEXT("journal_lines_total"), Hud->JournalTotal);
				J->SetNumberField(TEXT("journal_draws"), Hud->JournalDraws);
				J->SetNumberField(TEXT("journal_layouts"), Hud->JournalLayouts);
				J->SetNumberField(TEXT("hud_dial_size"), Hud->DialSize);
				J->SetNumberField(TEXT("hud_dial_tris"), Hud->DialTris);
				J->SetNumberField(TEXT("hud_dial_clicks"), Hud->DialClicks);
				J->SetNumberField(TEXT("hud_move_selected"), Hud->MoveDial.selected);
				J->SetNumberField(TEXT("hud_move_aggression"), Hud->MoveDial.aggression);
				J->SetNumberField(TEXT("hud_clock_selected"), Hud->ClockDial.selected);
				J->SetBoolField(TEXT("hud_clock_pulse"), Hud->ClockDial.pulse);
				J->SetNumberField(TEXT("hud_ring_angle"), Hud->ClockDial.ringAngle);
				J->SetNumberField(TEXT("hud_dial_smoke_clicks"), DialSmokeClicks);
				J->SetStringField(TEXT("hud_dial_keys"), FString::Join(DialKeyLog, TEXT(" ")));
				J->SetNumberField(TEXT("hud_faces"), Hud->FacesDrawn);
				J->SetNumberField(TEXT("log_message_lines"), Hud->LogLines[0]);
				J->SetNumberField(TEXT("log_item_lines"), Hud->LogLines[1]);
				J->SetNumberField(TEXT("log_clicks"), Hud->LogClicks);
				J->SetNumberField(TEXT("log_font_px"), Hud->LogFontPx);
				J->SetNumberField(TEXT("log_line_px"), Hud->LogLineHeight);
				J->SetStringField(TEXT("log_font"), Hud->LogFont);
				J->SetNumberField(TEXT("log_scroll_max"), Hud->MessageLog().bars[0].maxPos);
				J->SetNumberField(TEXT("log_scroll_pos"), Hud->MessageLog().bars[0].pos);
				J->SetNumberField(TEXT("hud_face_tiles"), Hud->FaceTiles);
				J->SetNumberField(TEXT("hud_face_clicks"), Hud->FaceClicks);
				J->SetNumberField(TEXT("hud_face_follows"), Hud->FaceFollows);
				J->SetNumberField(TEXT("hud_faces_smoke_clicks"), FacesSmokeClicks);
				J->SetNumberField(TEXT("hud_weapon_cells"), Hud->WeaponCells);
				J->SetNumberField(TEXT("hud_weapon_tiles"), Hud->WeaponTiles);
				J->SetNumberField(TEXT("hud_weapon_active"), Hud->WeaponActive);
				J->SetNumberField(TEXT("hud_weapon_clicks"), Hud->WeaponClicks);
				J->SetStringField(TEXT("hud_belt_items"), FString::Join(Hud->BeltItems, TEXT(",")));
				J->SetNumberField(TEXT("hud_belt_filled"), Hud->BeltFilled);
				J->SetNumberField(TEXT("hud_belt_tiles"), Hud->BeltTiles);
				J->SetNumberField(TEXT("hud_belt_clicks"), Hud->BeltClicks);
				J->SetNumberField(TEXT("belt_smoke_quick_given"), BeltQuickGiven);
				J->SetNumberField(TEXT("belt_smoke_quest_given"), BeltQuestGiven);
				J->SetNumberField(TEXT("belt_smoke_clicks"), BeltSmokeClicks);
				J->SetNumberField(TEXT("belt_smoke_pick_cell"), BeltSmokePickCell);
				J->SetNumberField(TEXT("belt_smoke_picked"), BeltSmokePicked);
				J->SetNumberField(TEXT("belt_smoke_unpicked"), BeltSmokeUnpicked);
				J->SetNumberField(TEXT("belt_smoke_inspected"), BeltSmokeInspected);
				if (TrophySmokeReport) J->SetObjectField(TEXT("trophies"), TrophySmokeReport);
				if (bTurnEaseSmoke) J->SetArrayField(TEXT("turn_ease"), TurnEaseSamples);
				if (bLogSmoke)
				{
					J->SetNumberField(TEXT("log_smoke_received"), LogSmokeReceived);
					J->SetNumberField(TEXT("log_smoke_clicks"), LogSmokeClicks);
					J->SetStringField(TEXT("log_smoke_tip"), LogSmokeTip);
					J->SetStringField(TEXT("log_smoke_states"), LogSmokeStates);
					J->SetStringField(TEXT("log_smoke_items"), FString::Join(LogSmokeItems, TEXT(",")));
				}
				J->SetStringField(TEXT("minimap_texture"), Hud->MapTexture);
				J->SetNumberField(TEXT("minimap_tris"), Hud->MapTris);
				J->SetNumberField(TEXT("minimap_marks"), Hud->MapMarks);
				J->SetNumberField(TEXT("minimap_units"), Hud->MapUnits);
				J->SetNumberField(TEXT("minimap_exits"), Hud->MapExits);
				J->SetNumberField(TEXT("minimap_quest_lights"), Hud->MapQuestLights);
				J->SetNumberField(TEXT("minimap_clicks"), Hud->MapClicks);
				J->SetNumberField(TEXT("minimap_gotos"), Hud->MapGotos);
				J->SetNumberField(TEXT("minimap_heading"), Hud->MapHeading);
				{
					FString Colors;
					for (const FLinearColor& Mark : Hud->MapMarkColors)
					{
						Colors += Mark.ToFColor(true).ToHex() + TEXT(" ");
					}
					J->SetStringField(TEXT("minimap_mark_colors"), Colors.TrimEnd());
				}
				if (bMinimapSmoke)
				{
					J->SetNumberField(TEXT("minimap_smoke_clicks"), MinimapSmokeClicks);
					J->SetStringField(TEXT("minimap_smoke_tip"), MinimapSmokeTip);
					J->SetStringField(TEXT("minimap_smoke_states"), MinimapSmokeStates);
					J->SetNumberField(TEXT("minimap_smoke_yaw"), MinimapSmokeYaw);
					J->SetNumberField(TEXT("minimap_smoke_moved_cm"), MinimapSmokeMoved);
					J->SetBoolField(TEXT("minimap_smoke_following_after"), bMinimapSmokeFollowing);
				}
				J->SetStringField(TEXT("belt_smoke_tip"), BeltSmokeTip);
				SpellSmokeFields(*J);
				J->SetNumberField(TEXT("weapons_smoke_given"), WeaponsGiven);
				J->SetNumberField(TEXT("weapons_smoke_clicks"), WeaponsSmokeClicks);
				J->SetNumberField(TEXT("weapons_smoke_blocked_frames"), WeaponsSmokeBlockedFrames);
				J->SetBoolField(TEXT("weapons_smoke_click_blocked"), WeaponsSmokeClickBlocked);
				J->SetStringField(TEXT("weapons_smoke_tip"), WeaponsSmokeTip.Replace(TEXT("\n"), TEXT(" | ")));
				if (const AEIPlayerController* WPC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
				{
					const AEIUnit* Hero = WPC->Selection().IsEmpty() ? nullptr : WPC->Selection()[0].Get();
					J->SetStringField(TEXT("hero_weapons"), Hero ? FString::Join(Hero->Weapons, TEXT(",")) : FString());
					J->SetStringField(TEXT("hero_weapon_cells"), Hero ? FString::Join(Hero->WeaponCells(), TEXT(",")) : FString());
				}
				if (const AEIPortraits* Faces = AEIPortraits::Get(GetWorld()))
				{
					J->SetNumberField(TEXT("portrait_faces"), Faces->NumFaces());
					J->SetNumberField(TEXT("portrait_faces_built"), Faces->FacesBuilt);
					J->SetNumberField(TEXT("portrait_faces_missing"), Faces->FacesMissing);
					J->SetStringField(TEXT("portrait_expression_shows"), FString::Printf(TEXT("%d/%d/%d/%d"), Faces->ExpressionShows[0],
						Faces->ExpressionShows[1], Faces->ExpressionShows[2], Faces->ExpressionShows[3]));
					J->SetStringField(TEXT("portrait_motions"), FString::Printf(TEXT("%d/%d/%d"), Faces->MotionsBegun[0], Faces->MotionsBegun[1], Faces->MotionsBegun[2]));
					J->SetNumberField(TEXT("portrait_flash_frames"), Faces->FlashFrames);
					J->SetNumberField(TEXT("portrait_captures"), Faces->Captures);
					J->SetStringField(TEXT("faces_smoke_expressions"), FacesSmokeExpressions);
					J->SetNumberField(TEXT("weapon_items"), Faces->NumItems());
					J->SetNumberField(TEXT("weapon_items_built"), Faces->ItemsBuilt);
					J->SetNumberField(TEXT("weapon_items_missing"), Faces->ItemsMissing);
				}
				if (const AEIPlayerController* FPC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
				{
					const AEIUnit* Followed = Cast<AEIUnit>(FPC->CameraFollowed());
					J->SetStringField(TEXT("camera_followed"), Followed ? Followed->DisplayName : FString());
					WriteNpcCameraSmoke(*J);
					FString Sel;
					for (const TWeakObjectPtr<AEIUnit>& U : FPC->Selection())
					{
						Sel += U.IsValid() ? U->DisplayName + TEXT(" ") : FString();
					}
					J->SetStringField(TEXT("selected_units"), Sel.TrimEnd());
				}
				J->SetNumberField(TEXT("game_time_dilation"), UGameplayStatics::GetGlobalTimeDilation(this));
				auto Pct = [](TArray<float> V, float P)
				{
					V.Sort();
					return V.IsEmpty() ? 0.0f : V[FMath::Clamp(int32(P * float(V.Num() - 1) + 0.5f), 0, V.Num() - 1)];
				};
				const float P50 = Pct(FrameMsAll, 0.5f);
				J->SetNumberField(TEXT("frame_samples"), FrameMsAll.Num());
				J->SetNumberField(TEXT("frame_ms_p50"), P50);
				J->SetNumberField(TEXT("frame_ms_p95"), Pct(FrameMsAll, 0.95f));
				J->SetNumberField(TEXT("frame_ms_p99"), Pct(FrameMsAll, 0.99f));
				J->SetNumberField(TEXT("frame_ms_max"), Pct(FrameMsAll, 1.0f));
				J->SetNumberField(TEXT("frame_hitches_2x"), FrameMsAll.FilterByPredicate([P50](float V) { return V > P50 * 2.0f; }).Num());
				J->SetNumberField(TEXT("frame_hitches_50ms"), FrameMsAll.FilterByPredicate([](float V) { return V > 50.0f; }).Num());
				J->SetNumberField(TEXT("game_ms_p50"), Pct(GameMsAll, 0.5f));
				J->SetNumberField(TEXT("render_ms_p50"), Pct(RenderMsAll, 0.5f));
				J->SetNumberField(TEXT("gpu_ms_p50"), Pct(GpuMsAll, 0.5f));
				J->SetNumberField(TEXT("gpu_ms_p99"), Pct(GpuMsAll, 0.99f));
				J->SetNumberField(TEXT("shader_jobs_max"), ShaderJobsMax);
				J->SetNumberField(TEXT("shader_job_frames"), ShaderJobFrames);
				J->SetNumberField(TEXT("journal_first_line"), Hud->JournalFirst);
				J->SetNumberField(TEXT("journal_thumb_top"), Hud->JournalThumbTop);
				J->SetNumberField(TEXT("journal_thumb_height"), Hud->JournalThumbHeight);
			}
		}
		if (!SmokeScript.IsEmpty())
		{
			TArray<FString> Out;
			for (const TPair<FString, float>& V : Script->Vars())
			{
				if (V.Key.StartsWith(TEXT("t.")))  // the snippet's own results
				{
					Out.Add(FString::Printf(TEXT("%s=%g"), *V.Key, V.Value));
				}
			}
			Out.Sort();
			J->SetStringField(TEXT("script_snippet"), SnippetResult);
			J->SetStringField(TEXT("script_snippet_vars"), FString::Join(Out, TEXT(", ")));
			if (bWalkTimestamps)
			{
				const TSharedRef<FJsonObject> Timing = MakeShared<FJsonObject>();
				Timing->SetNumberField(TEXT("schema"), 1);
				Timing->SetStringField(TEXT("clock"), TEXT("FPlatformTime::Cycles64; Windows QPC; frequency=1/GetSecondsPerCycle64; UTC bracketed by counters"));
				Timing->SetStringField(TEXT("dispatch_result"), SnippetResult);
				if (WalkDispatchBegin.IsValid()) Timing->SetObjectField(TEXT("dispatch_call_begin"), WalkDispatchBegin);
				if (WalkDispatchEnd.IsValid()) Timing->SetObjectField(TEXT("dispatch_call_end"), WalkDispatchEnd);
				Timing->SetArrayField(TEXT("variable_samples"), WalkTimestampSamples);
				Timing->SetBoolField(TEXT("overflow"), bWalkTimestampOverflow);
				J->SetObjectField(TEXT("walk_timestamps"), Timing);
			}
		}
		J->SetNumberField(TEXT("script_lights_now"), Script->LightsNow());
		{
			int32 Shadowed = 0, Lifted = 0;
			for (TActorIterator<AEIRayShadows> It(GetWorld()); It; ++It)
			{
				int32 Up = 0;
				Shadowed += It->ScriptShadows(Up);
				Lifted += Up;
			}
			J->SetNumberField(TEXT("script_lights_shadowed"), Shadowed);
			J->SetNumberField(TEXT("script_lights_lifted"), Lifted);
		}
		J->SetNumberField(TEXT("script_particle_sources_made"), Script->ParticleSourcesMade);
		J->SetNumberField(TEXT("script_particle_sources_unknown"), Script->ParticleSourcesUnknown);
		J->SetNumberField(TEXT("script_particle_sources_now"), Script->ParticleSourcesNow());
		J->SetNumberField(TEXT("script_particle_sizes"), Script->ParticleSizes);
		J->SetNumberField(TEXT("script_particle_moves"), Script->ParticleMoves);
		J->SetNumberField(TEXT("script_particle_stops"), Script->ParticleStops);
		J->SetNumberField(TEXT("script_particle_attaches"), Script->ParticleAttaches);
		J->SetNumberField(TEXT("script_bolts_made"), Script->BoltsMade);
		J->SetNumberField(TEXT("script_bolts_removed"), Script->BoltsRemoved);
		J->SetNumberField(TEXT("script_bolts_now"), Script->BoltsNow());
		if (const AEIParticles* Fx = AEIParticles::Find(this))
		{
			J->SetNumberField(TEXT("particle_script_move_steps"), Fx->ScriptMoveSteps);
			J->SetNumberField(TEXT("particle_carrier_death_stops"), Fx->CarrierDeathStops);
		}
		TArray<FString> Calm;
		for (const AEIUnit* U : Units)
		{
			const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (AI && AI->bScriptCalm)
			{
				Calm.Add(FString::Printf(TEXT("%s %s%s %.0f cm"), *U->MobName, *AI->StateName(), AI->bScriptRun ? TEXT(" run") : TEXT(""),
					FVector::Dist2D(U->GetActorLocation(), AI->ScriptPoint)));
			}
		}
		J->SetStringField(TEXT("script_calm_units"), FString::Join(Calm, TEXT(", ")));
		J->SetNumberField(TEXT("script_animations_missing"), Script->AnimationsMissing);
		TArray<FString> VarText;
		for (const TPair<FString, float>& V : Script->Vars())
		{
			VarText.Add(FString::Printf(TEXT("%s=%g"), *V.Key, V.Value));
		}
		J->SetStringField(TEXT("script_var_values"), FString::Join(VarText, TEXT(", ")));
	}
}

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

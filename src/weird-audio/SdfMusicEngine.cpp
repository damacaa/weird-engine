#include "weird-audio/SdfMusicEngine.h"

#include <algorithm>
#include <cmath>

#include "weird-renderer/components/Shape.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace WeirdEngine
{
	namespace WeirdAudio
	{
		namespace
		{
			constexpr float DOMAIN_RADIUS = SdfSong::DOMAIN_RADIUS;

			// Surface complexity estimation: finite-difference stencil and convergence guards
			constexpr float CURVATURE_STENCIL = 1.0f;
			constexpr int CURVATURE_NEWTON_STEPS = 3;
			constexpr float MIN_GRADIENT = 1e-4f;

			// Complexity -> tension curve exponent: keeps the low/mid range responsive.
			// Tension intentionally follows the cooler complexity scale, so effects are milder too.
			constexpr float COMPLEXITY_TENSION_CURVE = 0.8f;

			// Pad voices react more gently to complexity tension than lead/bass (dissonance reads louder on pads)
			constexpr float PAD_TENSION_SCALE = 0.45f;

			// Dynamic effect attack: fast but smooth fade-in (seconds to ~63% of target)
			constexpr float DUCK_ATTACK_TIME = 0.10f;
			constexpr float SURGE_ATTACK_TIME = 0.06f;
			constexpr float LEAD_DUCK_FADE_RATE = 8.0f; // Full lead fade-out in ~125 ms

			// Motion EMA rate (1/s): how fast m_motionLevel chases the sampled average.
			// Slow on purpose: imperfections in the domain sampling make instant motion
			// jitter (e.g. a spinning star measures differently each rotation step), and a
			// slow average lets those readings cancel out so the level stabilizes.
			// Time constant ~5.5s to reach ~63% of a new sustained motion level.
			constexpr float MOTION_EMA_RATE = 0.18f;

			bool isSongEmpty(const std::shared_ptr<SdfSong>& song)
			{
				if (!song)
					return true;
				return song->getRawShapeExpression() == nullptr;
			}

			float stepHash(int step, int salt)
			{
				uint32_t h = static_cast<uint32_t>(step) * 2654435761u;
				h ^= static_cast<uint32_t>(salt) * 1013904223u;
				h = (h ^ (h >> 13)) * 1274126177u;
				h = (h ^ (h >> 16));
				return static_cast<float>(h & 0xFFFF) / 65535.0f;
			}

			float distToParam(float dist, float sharpness = 0.18f)
			{
				// dist < 0 (inside) -> v near 1.0
				// dist = 0 (boundary) -> v = 0.5
				// dist > 0 (outside) -> v near 0.0
				// sharpness is 0.18f (scaled for 10x larger domain distances)
				float v = 1.0f / (1.0f + std::exp(dist * sharpness));
				return std::clamp(v, 0.0f, 1.0f);
			}

			inline uint32_t mixHash(uint32_t seed, uint32_t salt)
			{
				uint32_t h = seed ^ (salt * 0x9e3779b9u);
				h = (h ^ (h >> 16)) * 0x85ebca6bu;
				h = (h ^ (h >> 13)) * 0xc2b2ae35u;
				return h ^ (h >> 16);
			}

			inline float flushDenormal(float x)
			{
				return (std::abs(x) < 1e-15f) ? 0.0f : x;
			}

			inline float polyBlep(float t, float dt)
			{
				if (dt <= 0.0f)
				{
					return 0.0f;
				}
				if (t < dt)
				{
					t /= dt;
					return t + t - t * t - 1.0f;
				}
				if (t > 1.0f - dt)
				{
					t = (t - 1.0f) / dt;
					return t * t + t + t + 1.0f;
				}
				return 0.0f;
			}

			inline float computeVoiceEnvelope(const MusicVoice& voice, float t)
			{
				const float atk = (std::max)(voice.attack, 0.0002f);
				if (t < atk)
				{
					float u = t / atk;
					// Smooth quadratic ease-out attack: punchy and completely click-free
					return u * (2.0f - u);
				}

				const float dec = (std::max)(voice.decay, 0.01f);
				const float rel = (std::max)(voice.release, 0.01f);
				const float postAtk = t - atk;

				if (voice.hold <= 0.0f)
				{
					return expf(-postAtk / rel);
				}

				if (postAtk < voice.hold)
				{
					return voice.sustainLevel + (1.0f - voice.sustainLevel) * expf(-postAtk / dec);
				}

				const float holdEndLevel = voice.sustainLevel + (1.0f - voice.sustainLevel) * expf(-voice.hold / dec);
				return holdEndLevel * expf(-(postAtk - voice.hold) / rel);
			}

			inline float evaluateOscillator(WaveType type, float phaseNorm, float dt, float param, float time,
											float decay, int instrument)
			{
				const float p = phaseNorm * 2.0f * static_cast<float>(M_PI);
				switch (type)
				{
					case WaveType::BandlimitedSaw:
					{
						// True PolyBLEP analog sawtooth: rich, alias-free harmonics for the SVF
						float saw = (2.0f * phaseNorm - 1.0f) - polyBlep(phaseNorm, dt);
						return 0.58f * saw;
					}
					case WaveType::PulseSquare:
					{
						// PolyBLEP variable pulse width with subtle analog PWM on pads and leads
						float pwm = (instrument == 4) ? (0.075f * sinf(time * 2.0f * static_cast<float>(M_PI) * 0.85f))
									: (instrument == 0)
										? (0.045f * sinf(time * 2.0f * static_cast<float>(M_PI) * 1.35f))
										: 0.0f;
						float pw = std::clamp(param + pwm, 0.08f, 0.92f);
						float pulse = (phaseNorm < pw) ? 1.0f : -1.0f;
						pulse += polyBlep(phaseNorm, dt);
						float shifted = phaseNorm - pw;
						if (shifted < 0.0f)
						{
							shifted += 1.0f;
						}
						pulse -= polyBlep(shifted, dt);
						return 0.48f * pulse;
					}
					case WaveType::FMPluck:
					{
						// 2-op FM with warm fundamental body and decaying bell/EP modulator
						float modDecay = (std::max)(0.045f, decay * 0.42f);
						float modEnv = param * expf(-time / modDecay);
						float ratio = (instrument == 4) ? 3.0f : 2.0f;
						float fm = sinf(p + modEnv * sinf(p * ratio));
						return 0.78f * fm + 0.22f * sinf(p);
					}
					case WaveType::Wavefolder:
					{
						// Evolving Buchla-style sine fold with gentle envelope + breathing LFO
						float foldEnv = 0.72f + 0.28f * expf(-time / (std::max)(0.08f, decay * 0.55f));
						if (instrument == 4)
						{
							foldEnv += 0.16f * sinf(time * 2.0f * static_cast<float>(M_PI) * 0.55f);
						}
						return 0.88f * sinf(param * foldEnv * sinf(p));
					}
					case WaveType::SoftSine:
					default:
					{
						if (instrument == 1) // Warm bass: deep fundamental + analog 2nd/3rd harmonics
						{
							return 0.74f * sinf(p) + 0.26f * sinf(p * 2.0f) + 0.09f * sinf(p * 3.0f);
						}
						// Electric-piano / singing warm sine with delicate decaying tine attack
						float tine = 0.18f * expf(-time / 0.085f) * sinf(p * 3.0f) +
									 0.07f * expf(-time / 0.045f) * sinf(p * 5.0f);
						return 0.78f * sinf(p) + 0.17f * sinf(p * 2.0f) + tine;
					}
				}
			}

			// 7-note harmonic parent scales so chords always have intentional triads/7ths/9ths
			// even while melodies stay strictly in PentatonicMajor / PentatonicMinor.
			const int* getHarmonicScaleIntervals(MusicalScale scale)
			{
				static constexpr int major[7] = {0, 2, 4, 5, 7, 9, 11};
				static constexpr int minor[7] = {0, 2, 3, 5, 7, 8, 10};
				static constexpr int dorian[7] = {0, 2, 3, 5, 7, 9, 10};
				static constexpr int lydian[7] = {0, 2, 4, 6, 7, 9, 11};

				switch (scale)
				{
					case MusicalScale::PentatonicMinor:
					case MusicalScale::NaturalMinor:
						return minor;
					case MusicalScale::Dorian:
					case MusicalScale::Chromatic:
						return dorian;
					case MusicalScale::Lydian:
						return lydian;
					case MusicalScale::PentatonicMajor:
					case MusicalScale::Major:
					default:
						return major;
				}
			}

			int getHarmonicDegreeMidi(int rootMidi, MusicalScale scale, int degree, int octaveOffset = 0)
			{
				const int* iv = getHarmonicScaleIntervals(scale);
				int oct = degree / 7 + octaveOffset;
				int deg = degree % 7;
				if (deg < 0)
				{
					deg += 7;
					oct -= 1;
				}
				return rootMidi + oct * 12 + iv[deg];
			}

			struct ProgressionBank
			{
				std::array<int, 4> a1;
				std::array<int, 4> a2;
				std::array<int, 4> b;
				std::array<int, 4> outro;
			};

			const ProgressionBank& selectProgressionBank(MusicalScale scale, int bankIndex)
			{
				static constexpr ProgressionBank majorBanks[4] = {
					{{0, 4, 5, 3}, {0, 2, 3, 4}, {5, 3, 0, 4}, {3, 2, 1, 0}}, // Nostalgic / Emotional
					{{3, 0, 4, 5}, {3, 4, 2, 5}, {1, 4, 0, 5}, {3, 4, 0, 0}}, // Dreamy / Indie
					{{0, 5, 1, 4}, {2, 5, 1, 4}, {3, 2, 1, 4}, {1, 4, 0, 0}}, // Warm Neo-Jazz
					{{0, 3, 1, 4}, {0, 2, 5, 3}, {5, 1, 3, 4}, {3, 0, 4, 0}}, // Uplifting / Open
				};
				static constexpr ProgressionBank minorBanks[4] = {
					{{0, 5, 2, 6}, {0, 6, 5, 6}, {5, 6, 0, 2}, {5, 6, 0, 0}}, // Cinematic (i-bVI-bIII-bVII)
					{{0, 3, 5, 4}, {0, 2, 3, 5}, {5, 2, 6, 0}, {3, 6, 0, 0}}, // Synthwave / Moody
					{{0, 6, 5, 4}, {0, 2, 6, 3}, {3, 5, 2, 6}, {5, 4, 0, 0}}, // Melancholic / Soulful
					{{0, 5, 3, 6}, {0, 6, 3, 5}, {2, 6, 5, 4}, {3, 4, 0, 0}}, // Dark Driving
				};
				static constexpr ProgressionBank dorianBanks[3] = {
					{{0, 3, 0, 6}, {0, 3, 2, 3}, {6, 3, 0, 4}, {3, 6, 0, 0}}, // Groovy Rhodes (i-IV-i-bVII)
					{{0, 1, 2, 3}, {0, 6, 3, 0}, {2, 3, 6, 0}, {1, 3, 0, 0}}, // Neo-Soul Climb
					{{0, 6, 3, 4}, {0, 3, 6, 4}, {2, 6, 3, 0}, {3, 4, 0, 0}}, // Hypnotic Electronic
				};
				static constexpr ProgressionBank lydianBanks[3] = {
					{{0, 1, 0, 4}, {0, 1, 2, 4}, {5, 4, 1, 0}, {1, 4, 0, 0}}, // Sci-Fi Wonder (I-II-I-V)
					{{0, 4, 1, 2}, {0, 1, 5, 4}, {2, 1, 0, 4}, {1, 0, 4, 0}}, // Floating Cinematic
					{{0, 2, 1, 0}, {0, 4, 5, 1}, {5, 2, 1, 4}, {4, 1, 0, 0}}, // Ethereal Uplift
				};

				const int idx = (bankIndex < 0) ? 0 : bankIndex;
				switch (scale)
				{
					case MusicalScale::PentatonicMinor:
					case MusicalScale::NaturalMinor:
						return minorBanks[idx % 4];
					case MusicalScale::Dorian:
					case MusicalScale::Chromatic:
						return dorianBanks[idx % 3];
					case MusicalScale::Lydian:
						return lydianBanks[idx % 3];
					case MusicalScale::PentatonicMajor:
					case MusicalScale::Major:
					default:
						return majorBanks[idx % 4];
				}
			}

			int getChordForSectionBar(const ProgressionBank& bank, int phraseInSong, int barInPhrase)
			{
				const int bar = std::clamp(barInPhrase, 0, 3);
				if (phraseInSong == 4 || phraseInSong == 5)
				{
					return bank.b[bar];
				}
				if (phraseInSong == 2 || phraseInSong == 3)
				{
					return bank.a2[bar];
				}
				if (phraseInSong == 7)
				{
					return bank.outro[bar];
				}
				return bank.a1[bar];
			}

		} // namespace

		const std::array<glm::vec2, SdfMusicEngine::NUM_DOMAIN_SAMPLES>& SdfMusicEngine::getDomainSampleOffsets()
		{
			static const std::array<glm::vec2, NUM_DOMAIN_SAMPLES> s_offsets = []()
			{
				std::array<glm::vec2, NUM_DOMAIN_SAMPLES> pts{};
				constexpr float goldenAngle = 2.39996323f;
				for (size_t i = 0; i < NUM_DOMAIN_SAMPLES; ++i)
				{
					float r = DOMAIN_RADIUS *
							  std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(NUM_DOMAIN_SAMPLES));
					float theta = static_cast<float>(i) * goldenAngle;
					pts[i] = {r * std::cos(theta), r * std::sin(theta)};
				}
				return pts;
			}();
			return s_offsets;
		}

		std::array<glm::vec2, SdfMusicEngine::NUM_RING_SAMPLES> SdfMusicEngine::getRingSampleOffsets(float radius)
		{
			std::array<glm::vec2, NUM_RING_SAMPLES> pts{};
			constexpr float PI = 3.14159265358979323846f;
			for (size_t i = 0; i < NUM_RING_SAMPLES; ++i)
			{
				float angle = static_cast<float>(i) * (2.0f * PI / static_cast<float>(NUM_RING_SAMPLES));
				pts[i] = {radius * std::cos(angle), radius * std::sin(angle)};
			}
			return pts;
		}

		void SdfMusicEngine::StereoDelayBus::init(uint32_t sampleRate)
		{
			const size_t maxSamples = static_cast<size_t>(sampleRate * 1.25f) + 16;
			bufL.assign(maxSamples, 0.0f);
			bufR.assign(maxSamples, 0.0f);
			writeIdx = 0;
			currentDelaySamples = static_cast<float>(sampleRate) * 0.375f;
			targetDelaySamples = currentDelaySamples;
			lpL = lpR = hpL = hpR = prevInL = prevInR = 0.0f;
		}

		void SdfMusicEngine::StereoDelayBus::clear()
		{
			std::fill(bufL.begin(), bufL.end(), 0.0f);
			std::fill(bufR.begin(), bufR.end(), 0.0f);
			writeIdx = 0;
			lpL = lpR = hpL = hpR = prevInL = prevInR = 0.0f;
		}

		void SdfMusicEngine::StereoReverbBus::init(uint32_t sampleRate)
		{
			const float scale = static_cast<float>(sampleRate) / 44100.0f;
			static constexpr size_t baseLines[NUM_LINES] = {1607, 1973, 2381, 2857};
			static constexpr size_t baseDiffL[NUM_DIFFUSERS] = {211, 331};
			static constexpr size_t baseDiffR[NUM_DIFFUSERS] = {239, 367};

			for (size_t i = 0; i < NUM_LINES; ++i)
			{
				size_t len = (std::max)(static_cast<size_t>(64), static_cast<size_t>(baseLines[i] * scale));
				lines[i].assign(len, 0.0f);
				writeIdx[i] = 0;
				dampState[i] = 0.0f;
			}
			for (size_t i = 0; i < NUM_DIFFUSERS; ++i)
			{
				size_t lenL = (std::max)(static_cast<size_t>(32), static_cast<size_t>(baseDiffL[i] * scale));
				size_t lenR = (std::max)(static_cast<size_t>(32), static_cast<size_t>(baseDiffR[i] * scale));
				diffL[i].assign(lenL, 0.0f);
				diffR[i].assign(lenR, 0.0f);
				diffIdx[i] = 0;
			}
			modPhase = 0.0f;
			outHpStateL = outHpStateR = outHpPrevL = outHpPrevR = 0.0f;
		}

		void SdfMusicEngine::StereoReverbBus::clear()
		{
			for (size_t i = 0; i < NUM_LINES; ++i)
			{
				std::fill(lines[i].begin(), lines[i].end(), 0.0f);
				writeIdx[i] = 0;
				dampState[i] = 0.0f;
			}
			for (size_t i = 0; i < NUM_DIFFUSERS; ++i)
			{
				std::fill(diffL[i].begin(), diffL[i].end(), 0.0f);
				std::fill(diffR[i].begin(), diffR[i].end(), 0.0f);
				diffIdx[i] = 0;
			}
			outHpStateL = outHpStateR = outHpPrevL = outHpPrevR = 0.0f;
		}

		SdfMusicEngine::SdfMusicEngine()
		{
			m_activeVoices.reserve(MAX_MUSIC_VOICES);
			m_delayBus.init(m_sampleRate);
			m_reverbBus.init(m_sampleRate);
		}

		SdfMusicEngine::~SdfMusicEngine() {}

		void SdfMusicEngine::init(uint32_t sampleRate, uint32_t channels)
		{
			m_sampleRate = sampleRate;
			m_channels = channels;
			m_currentBeat = 0.0f;
			m_stepAccumulator = 0.0f;
			m_currentStep = 0;
			m_loopCycle = 0;
			m_activeVoices.clear();
			m_concussionFilterCutoff = 20000.0f;
			m_deathStage = 0;
			m_deathTimer = 0.0f;
			m_deathSilenceTimer = 0.0f;
			m_isDead = false;
			m_melodyDegree = 0;
			m_melodyLastInterval = 0;
			m_lastLeadStep = -99;
			m_lastLeadFreq = 0.0f;
			m_lastLeadMidi = -1;
			m_progressionBank = 0;
			m_grooveStyle = 0;
			m_swingAmount = 0.0f;
			m_prevChordCount = 0;
			m_chordStrumDir = 1;
			m_sidechainEnv = 0.0f;
			m_delayBus.init(sampleRate);
			m_reverbBus.init(sampleRate);
			m_shapeParams = ShapeMusicalParams{};
			m_motionLevel = 0.0f;
			m_motionNorm = 0.0f;
			m_fillRatio = -1.0f;
			m_tempoFromMotion = 1.0f;
			m_volumeFromFill = 0.65f;
			m_complexityLevel = 0.0f;
			m_complexityNorm = 0.0f;
			m_tensionFromComplexity = 0.0f;
			m_sampleIndex = 0;
			m_prevMotionDist = 0.0f;
			m_hasPrevMotionSample = false;
			m_domainFillSamples.fill(0.5f);
			m_domainMotionSamples.fill(0.0f);
			m_domainCurvatureSamples.fill(0.0f);
			m_surgeLevel = 0.0f;
			m_surgeTarget = 0.0f;
			m_surgeTimer = 0.0f;
			m_ducking = 0.0f;
			m_duckTarget = 0.0f;
			m_duckTimer = 0.0f;
			m_pendingSurgeImpact = false;
			m_surgeImpactCooldown = 0.0f;
			m_trackPlayStates.fill(TrackPlayState::Playing);

			m_currentSong = nullptr;
			m_queuedSong = nullptr;
		}

		void SdfMusicEngine::updateShapeParamsFromTraits()
		{
			if (m_overrideShapeParams)
			{
				return;
			}

			const float mass = m_visualTraits.mass;
			const float motion = m_visualTraits.motion;
			const float spikiness = m_visualTraits.spikiness;
			const float hollowness = m_visualTraits.hollowness;
			const float asymmetry = m_visualTraits.asymmetry;

			// 1. Tempo Factor: fast motion & lighter shapes push tempo factor higher
			m_shapeParams.tempoFactor = std::clamp(0.80f + 0.38f * motion + 0.10f * (1.0f - mass), 0.72f, 1.30f);

			// 2. Melody Density: spiky/lobed contours and active motion create busier lead hooks
			m_shapeParams.melodyDensity = std::clamp(0.20f + 0.44f * spikiness + 0.24f * motion, 0.16f, 0.86f);

			// 3. Harmony Richness: larger/heavier shapes play fuller chords (triads & 7ths)
			m_shapeParams.harmonyRichness =
				std::clamp(0.18f + 0.68f * mass + 0.10f * (1.0f - hollowness), 0.16f, 0.90f);

			// 4. Bass Weight: heavy, solid-core shapes bring deep sub-bass foundation
			m_shapeParams.bassWeight = std::clamp(0.24f + 0.54f * mass + 0.20f * (1.0f - hollowness), 0.22f, 0.92f);

			// 5. Percussion Energy: fast movement and sharp/spiky edges drive active drums
			m_shapeParams.percEnergy = std::clamp(0.16f + 0.52f * motion + 0.24f * spikiness, 0.15f, 0.90f);

			// 6. Brightness: smooth round shapes stay warm; spiky/sharp shapes open the filter & upper octave
			m_shapeParams.brightness = std::clamp(0.20f + 0.65f * spikiness, 0.18f, 0.88f);

			// 7. Syncopation: off-center asymmetry and hollow cutouts/rings add off-beat groove
			m_shapeParams.syncopation = std::clamp(0.14f + 0.45f * asymmetry + 0.30f * hollowness, 0.12f, 0.85f);

			// 8. Variation: intricate spiky, hollow, or asymmetric shapes unlock richer chord & melody changes
			m_shapeParams.variation =
				std::clamp(0.18f + 0.38f * spikiness + 0.24f * hollowness + 0.18f * asymmetry, 0.16f, 0.88f);
		}

		void SdfMusicEngine::sampleShapeParameters()
		{
			if (!m_currentSong || !m_currentSong->getRawShapeExpression())
			{
				m_visualTraits = ShapeVisualTraits{};
				if (!m_overrideShapeParams)
				{
					m_shapeParams = ShapeMusicalParams{};
				}
				return;
			}

			auto shape = m_currentSong->getRawShapeExpression();
			float r = m_currentSong->getSampleRadius();
			if (r <= 0.01f)
			{
				r = 20.0f;
			}

			float params[12]{};
			packSdfParameterPrefix(params, m_currentSong->getParameters(), static_cast<float>(m_sceneTime));

			auto evalAt = [&](float px, float py) -> float
			{
				params[9] = px;
				params[10] = py;
				return shape->getValue(params);
			};

			// 1. Center & Inner-Core Hollowness Analysis (Rotation-Invariant)
			// dCenter < 0 means solid interior; dCenter > 0 means hollow cutout / ring / eclipse
			float dCenter = evalAt(0.0f, 0.0f);
			float innerHoleScore = (dCenter > 0.0f) ? std::clamp((dCenter + 2.0f) / 14.0f, 0.0f, 1.0f) : 0.0f;
			if (dCenter <= 0.0f)
			{
				float coreSolidity = std::clamp(-dCenter / 24.0f, 0.0f, 1.0f);
				innerHoleScore = (1.0f - coreSolidity) * 0.35f;
			}

			// 2. 24-Angle Full-Circle Perimeter Profiling (Rotation-Invariant)
			// Evaluates the entire 360-degree silhouette so rotating a shape never changes its musical parameters
			const auto ringOffsets = getRingSampleOffsets(r);
			float R[NUM_RING_SAMPLES]{};
			float meanR = 0.0f;

			for (size_t i = 0; i < NUM_RING_SAMPLES; ++i)
			{
				float d = evalAt(ringOffsets[i].x, ringOffsets[i].y);
				R[i] = (std::max)(0.0f, r - d);
				meanR += R[i];
			}
			meanR /= static_cast<float>(NUM_RING_SAMPLES);

			// Radial variance & step-to-step angular roughness (0 for any smooth circle, high for stars/spikes)
			float varSum = 0.0f;
			float stepDiffSum = 0.0f;
			for (size_t i = 0; i < NUM_RING_SAMPLES; ++i)
			{
				float diff = R[i] - meanR;
				varSum += diff * diff;
				size_t nextIdx = (i + 1) % NUM_RING_SAMPLES;
				stepDiffSum += std::abs(R[i] - R[nextIdx]);
			}
			float stdDevR = std::sqrt(varSum / static_cast<float>(NUM_RING_SAMPLES));
			float avgStepDiff = stepDiffSum / static_cast<float>(NUM_RING_SAMPLES);

			// 180-degree opposite-pair rotational asymmetry across all 12 opposite pairs
			float asymSum = 0.0f;
			constexpr size_t HALF_RING = NUM_RING_SAMPLES / 2;
			for (size_t i = 0; i < HALF_RING; ++i)
			{
				float a = R[i];
				float b = R[i + HALF_RING];
				asymSum += std::abs(a - b) / (a + b + 2.0f);
			}
			float meanAsym = asymSum / static_cast<float>(HALF_RING);

			float reachNorm = std::clamp((meanR - 4.0f) / 26.0f, 0.0f, 1.0f);
			float fillNorm = std::clamp(m_fillRatio >= 0.0f ? m_fillRatio : reachNorm, 0.0f, 1.0f);
			float contourSpikiness = std::clamp((avgStepDiff / 4.2f) * 0.65f + (stdDevR / 9.0f) * 0.35f, 0.0f, 1.0f);

			m_visualTraits.mass = std::clamp(0.60f * fillNorm + 0.40f * reachNorm, 0.0f, 1.0f);
			m_visualTraits.motion = std::clamp(m_motionNorm, 0.0f, 1.0f);
			m_visualTraits.spikiness = std::clamp((std::max)(contourSpikiness, m_complexityNorm), 0.0f, 1.0f);
			m_visualTraits.hollowness = std::clamp(innerHoleScore, 0.0f, 1.0f);
			m_visualTraits.asymmetry = std::clamp(meanAsym * 2.2f, 0.0f, 1.0f);

			updateShapeParamsFromTraits();
		}

		float SdfMusicEngine::estimateSurfaceCurvature(const std::shared_ptr<IMathExpression>& shape, float* params,
													   glm::vec2 samplePoint, float sampleDist)
		{
			constexpr float H = CURVATURE_STENCIL;

			auto evalAt = [&](float px, float py) -> float
			{
				params[9] = px;
				params[10] = py;
				return shape->getValue(params);
			};

			auto gradientAt = [&](float px, float py, float& outX, float& outY)
			{
				outX = (evalAt(px + H, py) - evalAt(px - H, py)) / (2.0f * H);
				outY = (evalAt(px, py + H) - evalAt(px, py - H)) / (2.0f * H);
			};

			// Iterative Newton projection onto the surface. A single step is exact for an
			// ideal SDF, but repeated steps keep far samples accurate for non-unit gradients.
			float px = samplePoint.x;
			float py = samplePoint.y;
			float dist = sampleDist;
			for (int i = 0; i < CURVATURE_NEWTON_STEPS; ++i)
			{
				float gx = 0.0f;
				float gy = 0.0f;
				gradientAt(px, py, gx, gy);

				float gradMag = std::sqrt(gx * gx + gy * gy);
				if (!std::isfinite(gradMag) || gradMag < MIN_GRADIENT)
					return 0.0f;

				float step = std::clamp(dist, -DOMAIN_RADIUS * 0.5f, DOMAIN_RADIUS * 0.5f);
				px -= (gx / gradMag) * step;
				py -= (gy / gradMag) * step;
				dist = evalAt(px, py);
			}

			// Mean curvature of the field: kappa = laplacian(f) / |grad f|
			// (equals 1/R everywhere on a circle of radius R, hence complexity 0)
			float fCenter = evalAt(px, py);
			float fLeft = evalAt(px - H, py);
			float fRight = evalAt(px + H, py);
			float fDown = evalAt(px, py - H);
			float fUp = evalAt(px, py + H);

			float laplacian = (fLeft + fRight + fDown + fUp - 4.0f * fCenter) / (H * H);
			float sgx = (fRight - fLeft) / (2.0f * H);
			float sgy = (fUp - fDown) / (2.0f * H);
			float surfaceGradMag = std::sqrt(sgx * sgx + sgy * sgy);
			if (!std::isfinite(laplacian) || !std::isfinite(surfaceGradMag) || surfaceGradMag < MIN_GRADIENT)
				return 0.0f;

			float kappa = laplacian / surfaceGradMag;
			return std::isfinite(kappa) ? kappa : 0.0f;
		}

		void SdfMusicEngine::initDomainSamples()
		{
			if (!m_currentSong || !m_currentSong->getRawShapeExpression())
				return;

			auto shape = m_currentSong->getRawShapeExpression();
			const auto& sampleOffsets = getDomainSampleOffsets();

			constexpr float probeDt = 0.08f;
			float params[12]{};
			float paramsNext[12]{};
			packSdfParameterPrefix(params, m_currentSong->getParameters(), static_cast<float>(m_sceneTime));
			packSdfParameterPrefix(paramsNext, m_currentSong->getParameters(),
								   static_cast<float>(m_sceneTime) + probeDt);

			float totalFill = 0.0f;
			float totalMotion = 0.0f;
			float totalCurvature = 0.0f;
			float totalCurvatureSq = 0.0f;
			for (size_t i = 0; i < NUM_DOMAIN_SAMPLES && i < sampleOffsets.size(); ++i)
			{
				params[9] = sampleOffsets[i].x;
				params[10] = sampleOffsets[i].y;
				float d = shape->getValue(params);
				float fillVal = (d < 0.0f) ? 1.0f : 0.0f;
				m_domainFillSamples[i] = fillVal;

				paramsNext[9] = sampleOffsets[i].x;
				paramsNext[10] = sampleOffsets[i].y;
				float dNext = shape->getValue(paramsNext);
				float motionRate = std::abs(dNext - d) / probeDt;
				m_domainMotionSamples[i] = motionRate;
				totalMotion += motionRate;

				float kappa = estimateSurfaceCurvature(shape, params, sampleOffsets[i], d);
				m_domainCurvatureSamples[i] = kappa;
				totalCurvature += kappa;
				totalCurvatureSq += kappa * kappa;

				totalFill += fillVal;
			}

			m_fillRatio = totalFill / static_cast<float>(NUM_DOMAIN_SAMPLES);
			m_volumeFromFill = std::clamp(0.40f + 0.60f * std::sqrt(std::max(0.0f, m_fillRatio)), 0.35f, 1.0f);

			// Surface complexity: scale-normalized standard deviation of the sampled mean curvature.
			// Constant curvature (circle/line) yields exactly 0 regardless of size.
			float avgCurvature = totalCurvature / static_cast<float>(NUM_DOMAIN_SAMPLES);
			float variance =
				std::max(0.0f, totalCurvatureSq / static_cast<float>(NUM_DOMAIN_SAMPLES) - avgCurvature * avgCurvature);
			float characteristicRadius = DOMAIN_RADIUS * std::sqrt(std::max(m_fillRatio, 1e-3f));
			m_complexityLevel = std::sqrt(variance) * characteristicRadius;
			m_complexityNorm = m_complexityLevel / (m_complexityLevel + m_complexitySaturation);
			if (!m_overrideShapeParams)
			{
				m_tensionFromComplexity = std::pow(m_complexityNorm, COMPLEXITY_TENSION_CURVE);
			}

			m_motionLevel = totalMotion / static_cast<float>(NUM_DOMAIN_SAMPLES);
			m_motionNorm = std::clamp(m_motionLevel / 100.0f, 0.0f, 1.0f);
			m_tempoFromMotion = 0.45f + 0.75f * std::pow(m_motionNorm, 1.3f);

			m_sampleIndex = 0;
			m_hasPrevMotionSample = false;
			m_prevMotionDist = 0.0f;
		}

		void SdfMusicEngine::sampleDomainMotionAndFill(double sceneTime, double deltaTime)
		{
			if (!m_currentSong || !m_currentSong->getRawShapeExpression())
				return;

			auto shape = m_currentSong->getRawShapeExpression();

			const auto& sampleOffsets = getDomainSampleOffsets();
			if (sampleOffsets.empty())
				return;

			float params[12]{};
			packSdfParameterPrefix(params, m_currentSong->getParameters(), static_cast<float>(sceneTime));

			// Sample point for current frame
			size_t currentIndex = m_sampleIndex % sampleOffsets.size();
			const auto& currentPoint = sampleOffsets[currentIndex];

			// 1. Motion evaluation:
			// If we sampled currentPoint on previous update, compare distance to calculate delta
			if (m_hasPrevMotionSample)
			{
				params[9] = currentPoint.x;
				params[10] = currentPoint.y;
				float curDist = shape->getValue(params);

				float deltaDist = std::abs(curDist - m_prevMotionDist);
				float effDt = std::clamp(static_cast<float>(deltaTime), 0.001f, 0.1f);
				float motionRate = deltaDist / effDt;

				m_domainMotionSamples[currentIndex] = motionRate;
			}

			// 2. Next position sampling:
			// Advance index to select next point and record its baseline distance for next update
			size_t nextIndex = (m_sampleIndex + 1) % sampleOffsets.size();
			const auto& nextPoint = sampleOffsets[nextIndex];

			params[9] = nextPoint.x;
			params[10] = nextPoint.y;
			float nextDist = shape->getValue(params);

			m_prevMotionDist = nextDist;
			m_hasPrevMotionSample = true;
			m_sampleIndex = nextIndex;

			// 3. Domain fill evaluation:
			// Update the sampled position's inside/outside state
			m_domainFillSamples[nextIndex] = (nextDist < 0.0f) ? 1.0f : 0.0f;

			// 4. Surface complexity evaluation:
			// Project the sampled point onto the surface and measure its mean curvature
			m_domainCurvatureSamples[nextIndex] = estimateSurfaceCurvature(shape, params, nextPoint, nextDist);

			// Running average across all domain sample points:
			// Eliminates intra-song spatial oscillation for static shapes while adapting smoothly
			float totalFill = 0.0f;
			float totalMotion = 0.0f;
			float totalCurvature = 0.0f;
			float totalCurvatureSq = 0.0f;
			for (size_t i = 0; i < NUM_DOMAIN_SAMPLES; ++i)
			{
				totalFill += m_domainFillSamples[i];
				totalMotion += m_domainMotionSamples[i];

				float kappa = m_domainCurvatureSamples[i];
				totalCurvature += kappa;
				totalCurvatureSq += kappa * kappa;
			}

			float avgFill = totalFill / static_cast<float>(NUM_DOMAIN_SAMPLES);
			float avgMotion = totalMotion / static_cast<float>(NUM_DOMAIN_SAMPLES);
			float avgCurvature = totalCurvature / static_cast<float>(NUM_DOMAIN_SAMPLES);
			float curvatureVariance =
				std::max(0.0f, totalCurvatureSq / static_cast<float>(NUM_DOMAIN_SAMPLES) - avgCurvature * avgCurvature);
			float curvatureStdDev = std::sqrt(curvatureVariance);

			// Framerate-independent exponential moving average (~0.99 old / 0.01 new blend at 60 FPS)
			float dt = std::clamp(static_cast<float>(deltaTime), 0.0001f, 0.1f);
			float blend = 1.0f - std::exp(-dt * 0.75f);

			m_fillRatio += (avgFill - m_fillRatio) * blend;
			// Motion uses a much slower EMA than the other averages (see MOTION_EMA_RATE)
			float motionBlend = 1.0f - std::exp(-dt * MOTION_EMA_RATE);
			m_motionLevel += (avgMotion - m_motionLevel) * motionBlend;

			// Surface complexity: spread of mean curvature normalized by the characteristic shape size.
			// A perfect circle has constant curvature, so its standard deviation (and complexity) is 0.
			float characteristicRadius = DOMAIN_RADIUS * std::sqrt(std::max(m_fillRatio, 1e-3f));
			float rawComplexity = curvatureStdDev * characteristicRadius;
			m_complexityLevel += (rawComplexity - m_complexityLevel) * blend;
			m_complexityNorm = m_complexityLevel / (m_complexityLevel + m_complexitySaturation);
			if (!m_overrideShapeParams)
			{
				m_tensionFromComplexity = std::pow(m_complexityNorm, COMPLEXITY_TENSION_CURVE);
			}

			// Motion controls overall tempo:
			// If motion == 0 (still): tempo drops to 0.45x
			// If motion is moderate: tempo is ~1.0x
			// If motion is high: tempo caps at ~1.2x.
			// NOTE: The cap is deliberate! Uniformly speeding every track up past ~1.2x
			// sounds like a time-stretched recording instead of energetic music. Above that,
			// energy is expressed through the lead's generative note density instead of raw BPM.
			float motionNorm = std::clamp(m_motionLevel / 100.0f, 0.0f, 1.0f);
			m_motionNorm = motionNorm;
			m_tempoFromMotion = 0.45f + 0.75f * std::pow(motionNorm, 1.3f);

			// Fill ratio controls volume:
			// Bigger shape -> higher fill ratio -> louder volume
			// Smaller shape -> lower fill ratio -> quieter volume (with audible minimum floor)
			m_volumeFromFill = std::clamp(0.40f + 0.60f * std::sqrt(m_fillRatio), 0.35f, 1.0f);

			// Keep dynamic visual traits & musical parameters smoothly synced to live motion, fill, and curvature
			m_visualTraits.motion = m_motionNorm;
			m_visualTraits.mass = std::clamp(0.60f * m_fillRatio + 0.40f * m_visualTraits.mass, 0.0f, 1.0f);
			m_visualTraits.spikiness =
				std::clamp((std::max)(m_visualTraits.spikiness * 0.85f, m_complexityNorm), 0.0f, 1.0f);
			updateShapeParamsFromTraits();
		}

		void SdfMusicEngine::selectInstrumentRack(const ASTFingerprint& fp)
		{
			m_rack = InstrumentRack{};

			// Deterministic PRNG seeded by AST structural topology hash
			auto prngHash = [](uint32_t seed, uint32_t salt) -> uint32_t
			{
				uint32_t h = seed ^ (salt * 0x9e3779b9u);
				h = (h ^ (h >> 16)) * 0x85ebca6bu;
				h = (h ^ (h >> 13)) * 0xc2b2ae35u;
				return h ^ (h >> 16);
			};

			uint32_t hLead = prngHash(fp.structuralHash, 101);
			uint32_t hBass = prngHash(fp.structuralHash, 203);
			uint32_t hPad = prngHash(fp.structuralHash, 307);
			uint32_t hKit = prngHash(fp.structuralHash, 409);

			const float spikiness = m_visualTraits.spikiness;
			const float mass = m_visualTraits.mass;

			// Match instrument timbres to what the shape looks like (Smooth vs. Groovy vs. Spiky/Sharp):
			if (spikiness < 0.32f)
			{
				// Smooth / Round shape (circles, bubbles, soft waves) -> warm, clean timbres
				static constexpr WaveType smoothLeads[2] = {WaveType::SoftSine, WaveType::FMPluck};
				static constexpr WaveType smoothBass[2] = {WaveType::SoftSine, WaveType::FMPluck};
				static constexpr WaveType smoothPads[2] = {WaveType::SoftSine, WaveType::Wavefolder};
				m_rack.lead = smoothLeads[hLead % 2];
				m_rack.bass = smoothBass[hBass % 2];
				m_rack.pad = smoothPads[hPad % 2];
				m_rack.drumKit = (mass > 0.45f) ? 0 : 1; // Deep 808 or Acoustic Punch
			}
			else if (spikiness < 0.62f)
			{
				// Medium / Contoured shape -> expressive plucks, reedy squares, and wavefolders
				static constexpr WaveType midLeads[3] = {WaveType::FMPluck, WaveType::Wavefolder,
														 WaveType::PulseSquare};
				static constexpr WaveType midBass[3] = {WaveType::SoftSine, WaveType::PulseSquare, WaveType::FMPluck};
				static constexpr WaveType midPads[3] = {WaveType::SoftSine, WaveType::Wavefolder,
														WaveType::PulseSquare};
				m_rack.lead = midLeads[hLead % 3];
				m_rack.bass = midBass[hBass % 3];
				m_rack.pad = midPads[hPad % 3];
				m_rack.drumKit = static_cast<int>(hKit % 2); // 808 or Acoustic
			}
			else
			{
				// Spiky / Sharp shape (stars, shurikens, angular cutouts) -> crisp, cutting synth timbres
				static constexpr WaveType sharpLeads[3] = {WaveType::BandlimitedSaw, WaveType::PulseSquare,
														   WaveType::FMPluck};
				static constexpr WaveType sharpBass[2] = {WaveType::BandlimitedSaw, WaveType::PulseSquare};
				static constexpr WaveType sharpPads[3] = {WaveType::Wavefolder, WaveType::BandlimitedSaw,
														  WaveType::SoftSine};
				m_rack.lead = sharpLeads[hLead % 3];
				m_rack.bass = sharpBass[hBass % 2];
				m_rack.pad = sharpPads[hPad % 3];
				m_rack.drumKit = (hKit % 2 == 0) ? 2 : 1; // Industrial / 909 or Acoustic Punch
			}

			// Synthesis parameters shaped by visual traits + hash bits
			float normA = static_cast<float>(hLead & 0xFF) / 255.0f;
			float normB = static_cast<float>((hBass >> 8) & 0xFF) / 255.0f;

			m_rack.pulseWidth = 0.22f + 0.26f * normA;					// [0.22, 0.48]
			m_rack.fmModIndex = 1.0f + 1.8f * spikiness + 0.8f * normB; // Smooth = gentle bell, Spiky = metallic bite
			m_rack.foldDrive = 1.4f + 1.6f * spikiness + 0.5f * mass;	// Smooth = warm fold, Spiky = rich harmonics

			generateSongIdentity();
		}

		void SdfMusicEngine::generateSongIdentity()
		{
			m_prevChordCount = 0;
			m_chordStrumDir = 1;
			m_lastLeadStep = -99;
			m_lastLeadFreq = 0.0f;
			m_lastLeadMidi = -1;

			if (!m_currentSong || !m_currentSong->getRawShapeExpression())
			{
				return;
			}

			const uint32_t seed = m_currentSong->getFingerprint().structuralHash;
			const uint32_t hProg = mixHash(seed, 701u);
			const uint32_t hGroove = mixHash(seed, 709u);
			const uint32_t hSwing = mixHash(seed, 719u);

			m_progressionBank = static_cast<int>(hProg % 12u);

			// Choose groove archetype from visual traits + hash so songs feel genuinely distinct
			if (m_visualTraits.motion < 0.25f && m_visualTraits.spikiness < 0.45f)
			{
				m_grooveStyle = (hGroove % 2u == 0u) ? 2 : 0; // Half-time Ambient or Chill Pocket
			}
			else if (m_visualTraits.spikiness > 0.58f)
			{
				m_grooveStyle = (hGroove % 2u == 0u) ? 1 : 3; // Driving Synthwave or Syncopated Electro
			}
			else
			{
				m_grooveStyle = static_cast<int>(hGroove % 4u);
			}

			// Subtle musical swing pocket (higher on groovy/asymmetric/Dorian/chill songs, straighter on driving)
			const MusicalScale scale = m_currentSong->getScale();
			float swingBase = (m_grooveStyle == 1) ? 0.02f : ((m_grooveStyle == 0) ? 0.11f : 0.06f);
			if (scale == MusicalScale::Dorian || scale == MusicalScale::PentatonicMinor)
			{
				swingBase += 0.03f;
			}
			float swingJitter = (static_cast<float>(hSwing & 0xFFu) / 255.0f) * 0.04f;
			m_swingAmount = std::clamp(swingBase + 0.04f * m_visualTraits.asymmetry + swingJitter, 0.0f, 0.17f);

			// Sample 16 points around the SDF perimeter to sculpt two contrasting 1-bar motifs (A and B)
			auto shape = m_currentSong->getRawShapeExpression();
			float sampleR = m_currentSong->getSampleRadius();
			if (sampleR <= 0.01f)
			{
				sampleR = 20.0f;
			}
			float params[12]{};
			packSdfParameterPrefix(params, m_currentSong->getParameters(), static_cast<float>(m_sceneTime));

			std::array<float, 16> contour{};
			float cMin = 1e9f;
			float cMax = -1e9f;
			for (int i = 0; i < 16; ++i)
			{
				float theta = (static_cast<float>(i) / 16.0f) * 2.0f * static_cast<float>(M_PI);
				params[9] = sampleR * std::cos(theta);
				params[10] = sampleR * std::sin(theta);
				float reach = (std::max)(0.0f, sampleR - shape->getValue(params));
				contour[i] = reach;
				cMin = (std::min)(cMin, reach);
				cMax = (std::max)(cMax, reach);
			}
			float cSpan = (std::max)(0.5f, cMax - cMin);

			// 8 curated rhythmic cells (bitmasks over 16th steps 0..15) with real phrasing & breathing space
			static constexpr uint16_t rhythmCells[8] = {
				// 0: Syncopated hook (0, 3, 6, 10) - classic catchy pop/synthwave
				(1u << 0) | (1u << 3) | (1u << 6) | (1u << 10),
				// 1: Tresillo groove (0, 3, 6, 8, 12)
				(1u << 0) | (1u << 3) | (1u << 6) | (1u << 8) | (1u << 12),
				// 2: Call & leap (0, 2, 4, 8, 10)
				(1u << 0) | (1u << 2) | (1u << 4) | (1u << 8) | (1u << 10),
				// 3: Dreamy offbeat float (0, 6, 10, 12)
				(1u << 0) | (1u << 6) | (1u << 10) | (1u << 12),
				// 4: Soulful motif (0, 2, 6, 8, 11)
				(1u << 0) | (1u << 2) | (1u << 6) | (1u << 8) | (1u << 11),
				// 5: Driving melodic run (0, 2, 4, 6, 10, 12)
				(1u << 0) | (1u << 2) | (1u << 4) | (1u << 6) | (1u << 10) | (1u << 12),
				// 6: Spacious vocal (0, 4, 10)
				(1u << 0) | (1u << 4) | (1u << 10),
				// 7: Bouncy question (2, 4, 7, 10, 12)
				(1u << 2) | (1u << 4) | (1u << 7) | (1u << 10) | (1u << 12),
			};

			auto buildMotif = [&](uint32_t motifSalt, int contourShift, bool invertContour) -> SongMotif
			{
				SongMotif motif{};
				const uint32_t hm = mixHash(seed, motifSalt);
				uint16_t mask = rhythmCells[hm % 8u];

				// Shape melody density can subtly add 1 tasteful passing 8th or drop 1 tail onset
				if (m_shapeParams.melodyDensity > 0.62f)
				{
					int extraStep = ((hm >> 5) & 1u) ? 14 : 8;
					mask |= static_cast<uint16_t>(1u << extraStep);
				}
				else if (m_shapeParams.melodyDensity < 0.30f)
				{
					mask &= static_cast<uint16_t>(~(1u << 12));
				}

				for (int s = 0; s < 16; ++s)
				{
					motif.rhythmMask[s] = ((mask >> s) & 1u) != 0u;
				}

				// Sculpt pitch contour with Narmour gap-fill (leaps resolve by stepping back!)
				int prevOffset = 0;
				int prevInterval = 0;
				bool firstOnset = true;

				for (int s = 0; s < 16; ++s)
				{
					if (!motif.rhythmMask[s])
					{
						continue;
					}

					float normC = (contour[(s + contourShift) % 16] - cMin) / cSpan;
					if (invertContour)
					{
						normC = 1.0f - normC;
					}
					// Combine SDF silhouette with deterministic musical arch so circular shapes still sing!
					float archBias = std::sin((static_cast<float>(s) / 14.0f) * static_cast<float>(M_PI));
					float hashNudge =
						(static_cast<float>((mixHash(hm, static_cast<uint32_t>(s + 1)) & 0xFFu)) / 255.0f - 0.5f) *
						0.55f;
					float blended = std::clamp(0.45f * normC + 0.35f * archBias + 0.20f + hashNudge, 0.0f, 1.0f);
					int target = static_cast<int>(std::lround(blended * 6.0f)) - 1; // [-1 .. +5] scale steps

					if (firstOnset)
					{
						// Anchor motif cleanly on root, 3rd, or 5th offset
						static constexpr int starts[3] = {0, 2, 4};
						target = starts[(hm >> 8) % 3u];
						firstOnset = false;
					}
					else
					{
						// Narmour gap-fill: after a leap (>= 3 steps), step back smoothly in the opposite direction
						if (std::abs(prevInterval) >= 3)
						{
							int stepBack = (prevInterval > 0) ? -1 : 1;
							target = prevOffset + stepBack;
						}
						else
						{
							int interval = target - prevOffset;
							// Avoid stale repeated notes on consecutive beats unless intentional
							if (interval == 0 && ((mixHash(hm, static_cast<uint32_t>(s + 31)) & 3u) != 0u))
							{
								target += (s < 8) ? 1 : -1;
							}
							else if (std::abs(interval) > 4)
							{
								target = prevOffset + ((interval > 0) ? 3 : -3);
							}
						}
					}

					target = std::clamp(target, -2, 6);
					motif.contourOffsets[s] = static_cast<int8_t>(target);
					prevInterval = target - prevOffset;
					prevOffset = target;

					// Accent downbeats, syncopated anticipations, and contour peaks
					motif.accentMask[s] = (s == 0) || (s % 4 == 3) || (target >= 4);
				}

				// Compute expressive durations from inter-onset gaps (short pickups into sustained notes)
				for (int s = 0; s < 16; ++s)
				{
					if (!motif.rhythmMask[s])
					{
						continue;
					}
					int gap = 16 - s;
					for (int n = s + 1; n < 16; ++n)
					{
						if (motif.rhythmMask[n])
						{
							gap = n - s;
							break;
						}
					}
					float beats = static_cast<float>(gap) * 0.25f;
					// Slight legato sustain on longer notes, crisp articulation on short steps
					motif.noteBeats[s] = std::clamp(beats * ((gap >= 3) ? 0.92f : 0.80f), 0.20f, 1.85f);
				}

				motif.hasPickup = ((hm >> 12) % 3u) != 0u;
				motif.pickupOffset = ((hm >> 14) & 1u) ? -1 : 1;
				return motif;
			};

			m_motifA = buildMotif(811u, 0, false);
			m_motifB = buildMotif(823u, 5, true);
		}

		void SdfMusicEngine::resampleShape()
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			initDomainSamples();
			sampleShapeParameters();
		}

		void SdfMusicEngine::setSong(std::shared_ptr<SdfSong> song, bool beatSynced)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			if (m_currentSong == song && song != nullptr)
			{
				return;
			}
			if (!m_currentSong || !beatSynced)
			{
				m_currentSong = std::move(song);
				m_queuedSong = nullptr;
				m_currentStep = 0;
				m_loopCycle = 0;
				m_stepAccumulator = 0.0f;
				m_currentBeat = 0.0f;
				m_melodyDegree = 0;
				m_melodyLastInterval = 0;
				m_lastLeadStep = -99;
				m_lastLeadFreq = 0.0f;
				m_lastLeadMidi = -1;
				m_prevChordCount = 0;
				m_sidechainEnv = 0.0f;
				initDomainSamples();
				sampleShapeParameters();

				if (isSongEmpty(m_currentSong))
				{
					for (auto& voice : m_activeVoices)
					{
						if (!voice.finished && voice.fadeRate <= 0.0f)
						{
							voice.fadeRate = (std::max)(voice.fadeGain, 0.01f) / 0.005f;
						}
					}
					m_delayBus.clear();
					m_reverbBus.clear();
					m_rack = InstrumentRack{};
				}
				else
				{
					selectInstrumentRack(m_currentSong->getFingerprint());
				}
			}
			else
			{
				m_queuedSong = std::move(song);
			}
		}

		std::shared_ptr<SdfSong> SdfMusicEngine::getCurrentSong() const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			return m_currentSong;
		}

		void SdfMusicEngine::queueSong(std::shared_ptr<SdfSong> nextSong)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			m_queuedSong = std::move(nextSong);
		}

		void SdfMusicEngine::setTrackEnabled(MusicTrack track, bool enabled)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			switch (track)
			{
				case MusicTrack::Lead:
					m_tracks.lead = enabled;
					break;
				case MusicTrack::Bass:
					m_tracks.bass = enabled;
					break;
				case MusicTrack::Pad:
					m_tracks.pad = enabled;
					break;
				case MusicTrack::Drums:
					m_tracks.drums = enabled;
					break;
			}
		}

		bool SdfMusicEngine::isTrackEnabled(MusicTrack track) const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			switch (track)
			{
				case MusicTrack::Lead:
					return m_tracks.lead;
				case MusicTrack::Bass:
					return m_tracks.bass;
				case MusicTrack::Pad:
					return m_tracks.pad;
				case MusicTrack::Drums:
					return m_tracks.drums;
			}
			return true;
		}

		TrackPlayState SdfMusicEngine::getTrackPlayState(MusicTrack track) const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			size_t idx = static_cast<size_t>(track);
			if (idx < m_trackPlayStates.size())
			{
				return m_trackPlayStates[idx];
			}
			return TrackPlayState::Playing;
		}

		void SdfMusicEngine::triggerPositiveFeedback(float intensity)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			float clamped = std::clamp(intensity, 0.1f, 2.0f);
			if (m_currentSong)
			{
				// Crisp, satisfying acoustic UI click in-key with the song (octave 5: MIDI 67-79, ~400-800 Hz)
				int noteMidi = m_currentSong->getRootMidi();
				while (noteMidi < 67)
					noteMidi += 12;
				while (noteMidi > 79)
					noteMidi -= 12;
				float freq = m_currentSong->midiToFrequency(noteMidi);
				playNote(freq, 0.85f * clamped, 0.075f, 8, 0.0f, 16000.0f);
			}
			else
			{
				playNote(587.33f, 0.85f * clamped, 0.075f, 8, 0.0f, 16000.0f);
			}
		}

		void SdfMusicEngine::triggerNegativeFeedback(float intensity)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			float clamped = std::clamp(intensity, 0.1f, 2.0f);
			if (m_currentSong)
			{
				// Clear negative feedback for invalid input: short, responsive descending dissonant interval
				// Anchor pitch in mid-register (MIDI 58-70) so phone and laptop speakers reproduce it clearly
				int baseMidi = m_currentSong->getRootMidi();
				while (baseMidi < 58)
					baseMidi += 12;
				while (baseMidi > 70)
					baseMidi -= 12;

				int note1 = baseMidi;
				int note2 = baseMidi + 1; // Minor second dissonance (produces acoustic beating buzz)
				float freq1 = m_currentSong->midiToFrequency(note1);
				float freq2 = m_currentSong->midiToFrequency(note2);

				playNote(freq1, 0.65f * clamped, 0.15f, 9, -0.06f, 5000.0f);
				playNote(freq2, 0.55f * clamped, 0.15f, 9, 0.06f, 5000.0f);
			}
			else
			{
				playNote(261.63f, 0.65f * clamped, 0.15f, 9, -0.06f, 5000.0f);
				playNote(277.18f, 0.55f * clamped, 0.15f, 9, 0.06f, 5000.0f);
			}
		}

		void SdfMusicEngine::triggerDeath()
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			m_isDead = true;
			m_deathStage = 1; // Stage 1: Lead stops queuing new notes; active notes fade naturally
			m_deathTimer = 0.0f;
			m_deathSilenceTimer = 0.0f;
		}

		bool SdfMusicEngine::isTrackDead(MusicTrack track) const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			if (!m_isDead)
				return false;

			switch (track)
			{
				case MusicTrack::Lead:
					return m_deathStage >= 1;
				case MusicTrack::Drums:
					return m_deathStage >= 2;
				case MusicTrack::Pad:
					return m_deathStage >= 3;
				case MusicTrack::Bass:
					return m_deathStage >= 4;
				default:
					return false;
			}
		}

		void SdfMusicEngine::duck(float amount)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			m_duckTarget = (std::min)(1.0f, m_duckTarget + amount);
			// Peak hold: sustained danger hold (up to 8.0s)
			m_duckTimer = (std::min)(8.0f, (std::max)(m_duckTimer, 2.5f) + amount * 3.5f);
			m_surgeTarget = (std::max)(0.0f, m_surgeTarget - amount * 0.8f);
			m_surgeTimer = 0.0f;

			// Immediately mark Lead as Ducked
			m_trackPlayStates[static_cast<size_t>(MusicTrack::Lead)] = TrackPlayState::Ducked;

			// Fade out any ringing lead voices smoothly over ~125 ms instead of truncating
			// their decay envelope (which caused audible pops on big ducks)
			for (auto& voice : m_activeVoices)
			{
				if (voice.instrument == 0) // Lead
				{
					voice.fadeRate = (std::max)(voice.fadeRate, LEAD_DUCK_FADE_RATE);
				}
			}
		}

		void SdfMusicEngine::surge(float amount)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			m_duckTarget = (std::max)(0.0f, m_duckTarget - amount * 0.8f);
			m_duckTimer = 0.0f;

			// If surge was low, schedule a beat-synced impact accent on the next beat downbeat
			if (m_surgeTarget < 0.25f && m_surgeImpactCooldown <= 0.0f)
			{
				m_pendingSurgeImpact = true;
			}

			m_surgeTarget = (std::min)(1.0f, m_surgeTarget + amount);
			// Peak hold: sustained hold on hits (up to 6.0s), before slow linear decay begins
			m_surgeTimer = (std::min)(6.0f, (std::max)(m_surgeTimer, 1.8f) + amount * 2.5f);
		}

		void SdfMusicEngine::resetDynamicEffects()
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			m_ducking = 0.0f;
			m_duckTarget = 0.0f;
			m_duckTimer = 0.0f;
			m_surgeLevel = 0.0f;
			m_surgeTarget = 0.0f;
			m_surgeTimer = 0.0f;
			m_pendingSurgeImpact = false;
			m_surgeImpactCooldown = 0.0f;

			m_positiveTimer = 0.0f;
			m_positivePitchOffset = 0.0f;
			m_negativeTimer = 0.0f;
			m_concussionFilterCutoff = 20000.0f;
			m_detuneAmount = 0.0f;
			m_isDead = false;
			m_deathStage = 0;
			m_deathTimer = 0.0f;
			m_deathSilenceTimer = 0.0f;

			m_trackPlayStates.fill(TrackPlayState::Playing);
		}

		float SdfMusicEngine::quantizeToSongScale(float rawFreq) const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			if (!m_currentSong || rawFreq <= 20.0f)
				return rawFreq > 20.0f ? rawFreq : 440.0f;

			float midiNote = 69.0f + 12.0f * std::log2(rawFreq / 440.0f);
			int roundedMidi = static_cast<int>(std::round(midiNote));

			int minDiff = 100;
			int bestMidi = roundedMidi;
			for (int d = -10; d <= 20; ++d)
			{
				int candidateMidi = m_currentSong->getScaleDegreeMidi(d);
				int diff = std::abs(candidateMidi - roundedMidi);
				if (diff < minDiff)
				{
					minDiff = diff;
					bestMidi = candidateMidi;
				}
			}
			return m_currentSong->midiToFrequency(bestMidi);
		}

		void SdfMusicEngine::update(double deltaTime, double sceneTime)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			if (!m_playing || !m_currentSong)
				return;

			float dt = static_cast<float>(deltaTime);
			m_sceneTime = sceneTime;

			// Sample domain motion & fill ratio dynamically
			sampleDomainMotionAndFill(sceneTime, deltaTime);

			// 1. Recover dynamic feedback parameters smoothly
			if (m_positiveTimer > 0.0f)
			{
				m_positiveTimer -= dt;
				if (m_positiveTimer <= 0.0f)
				{
					m_positivePitchOffset = 0.0f;
				}
			}

			if (m_concussionFilterCutoff < 20000.0f)
			{
				m_concussionFilterCutoff += (20000.0f - m_concussionFilterCutoff) * (std::min)(1.0f, dt * 2.5f);
			}

			if (m_detuneAmount > 0.0f)
			{
				m_detuneAmount = (std::max)(0.0f, m_detuneAmount - dt * 0.2f);
			}

			if (m_surgeTimer > 0.0f)
			{
				m_surgeTimer = (std::max)(0.0f, m_surgeTimer - dt);
			}
			else if (m_surgeTarget > 0.0f)
			{
				// Smooth slow decay from 1.0 to 0.0 over ~14-15 seconds (dt * 0.07f)
				m_surgeTarget = (std::max)(0.0f, m_surgeTarget - dt * 0.07f);
			}

			if (m_duckTimer > 0.0f)
			{
				m_duckTimer = (std::max)(0.0f, m_duckTimer - dt);
			}
			else if (m_duckTarget > 0.0f)
			{
				// Smooth recovery over ~26-28 seconds
				m_duckTarget = (std::max)(0.0f, m_duckTarget - dt * 0.038f);
			}

			// Rapid-but-smooth attack: the audible levels chase their targets instead of
			// jumping, so duck/surge fade in without clicks or abrupt timbre changes
			float attackDt = std::clamp(dt, 0.0f, 0.1f);
			float duckAttack = 1.0f - std::exp(-attackDt / DUCK_ATTACK_TIME);
			float surgeAttack = 1.0f - std::exp(-attackDt / SURGE_ATTACK_TIME);
			m_ducking += (m_duckTarget - m_ducking) * duckAttack;
			m_surgeLevel += (m_surgeTarget - m_surgeLevel) * surgeAttack;
			if (m_ducking < 1e-4f)
			{
				m_ducking = 0.0f;
			}
			if (m_surgeLevel < 1e-4f)
			{
				m_surgeLevel = 0.0f;
			}

			if (m_surgeImpactCooldown > 0.0f)
			{
				m_surgeImpactCooldown = (std::max)(0.0f, m_surgeImpactCooldown - dt);
			}

			if (m_isDead)
			{
				m_deathTimer += dt;
				if (m_deathStage >= 4)
				{
					m_deathSilenceTimer += dt;
				}
				// Generous safety timer: advance stage every 1.5s if tempo is stopped or ultra slow
				if (m_deathTimer >= 1.50f && m_deathStage >= 1 && m_deathStage < 4)
				{
					m_deathStage++;
					m_deathTimer = 0.0f;
				}
			}
			else
			{
				m_deathStage = 0;
				m_deathTimer = 0.0f;
				m_deathSilenceTimer = 0.0f;
			}

			// 2. Tempo calculations based on song base tempo, motion-derived tempo, shape tempo factor,
			// surge, and duck
			float baseTempo = m_currentSong->getTempo() * m_shapeParams.tempoFactor * m_tempoFromMotion;
			float surgeTempoMult = 1.0f + 0.18f * m_surgeLevel;
			float duckTempoMult = 1.0f - 0.16f * m_ducking; // Noticeable heavy heartbeat drag (-16% max)
			float dynamicTempo = baseTempo * surgeTempoMult * duckTempoMult;
			if (dynamicTempo < 5.0f)
				return;

			// 16th note step duration (4 steps per beat)
			float beatSec = 60.0f / (std::max)(20.0f, dynamicTempo);
			// Keep stereo ping-pong delay locked to a musical dotted-8th note (0.75 * beatSec)
			float targetDelaySec = std::clamp(beatSec * 0.75f, 0.10f, 1.15f);
			m_delayBus.targetDelaySamples = targetDelaySec * static_cast<float>(m_sampleRate);

			float stepDuration = beatSec / 4.0f;
			m_stepAccumulator += dt;

			while (m_stepAccumulator >= stepDuration)
			{
				m_stepAccumulator -= stepDuration;

				int stepInBar = m_currentStep % 16;
				bool isQuarterBeat = (stepInBar % 4 == 0);
				// Half-bar boundary (every 2 beats / 8 sixteenth steps):
				bool isHalfBar = (stepInBar == 0 || stepInBar == 8);

				// Beat-synchronized track death (every 2 beats / half measure):
				// Tracks stop queuing new notes sequentially, allowing all active notes to ring out and fade naturally
				// Stage 1 (on triggerDeath): Lead stops queuing new notes; active lead notes fade naturally
				// Stage 2 (2 beats later): Drums stop queuing new hits; drum tails ring out and fade naturally
				// Stage 3 (2 beats later): Pad stops queuing new chords; existing chord voices fade naturally
				// Stage 4 (2 beats later): Bass stops queuing new notes; bass notes resonate & fade away naturally
				if (m_isDead && isHalfBar && m_deathTimer > 0.35f && m_deathStage >= 1 && m_deathStage < 4)
				{
					m_deathStage++;
					m_deathTimer = 0.0f;
				}

				// Check for beat-synced song transition on downbeats (every 4 steps = 1 beat)
				if (isQuarterBeat && m_queuedSong)
				{
					std::lock_guard<std::recursive_mutex> lock(m_songMutex);
					if (m_queuedSong)
					{
						m_currentSong = std::move(m_queuedSong);
						m_queuedSong = nullptr;
						m_loopCycle = 0;
						m_melodyDegree = 0;
						m_melodyLastInterval = 0;
						m_lastLeadStep = -99;
						m_lastLeadFreq = 0.0f;
						m_lastLeadMidi = -1;
						m_prevChordCount = 0;
						initDomainSamples();
						sampleShapeParameters();

						if (isSongEmpty(m_currentSong))
						{
							for (auto& voice : m_activeVoices)
							{
								if (!voice.finished && voice.fadeRate <= 0.0f)
								{
									voice.fadeRate = (std::max)(voice.fadeGain, 0.01f) / 0.005f;
								}
							}
							m_delayBus.clear();
							m_reverbBus.clear();
							m_rack = InstrumentRack{};
						}
						else
						{
							selectInstrumentRack(m_currentSong->getFingerprint());
							int root = m_currentSong->getRootMidi();
							playNote(m_currentSong->midiToFrequency(root), 0.35f, 1.4f, 4, 0.0f, 3600.0f);
						}
					}
				}

				on16thStep(m_currentStep);
				m_currentStep = (m_currentStep + 1) % 512;
				if (m_currentStep == 0)
				{
					++m_loopCycle;
				}
				m_currentBeat = static_cast<float>(m_currentStep) / 4.0f;
			}
		}

		void SdfMusicEngine::on16thStep(int step)
		{
			if (isSongEmpty(m_currentSong))
				return;

			evaluateShapeDrivenAtStep(step);
		}

		void SdfMusicEngine::evaluateShapeDrivenAtStep(int step)
		{
			float baseTempo = m_currentSong->getTempo() * m_shapeParams.tempoFactor * m_tempoFromMotion;
			float surgeTempoMult = 1.0f + 0.18f * m_surgeLevel;
			float dynamicTempo = baseTempo * surgeTempoMult;
			float beatSec = 60.0f / (std::max)(20.0f, dynamicTempo);
			float stepSec = beatSec * 0.25f;

			int stepInBar = step % 16;						 // 16th note step in 4/4 bar (0..15)
			int barInSong = (step / 16) % 32;				 // 32-bar evolving soundtrack loop (0..31)
			int phraseInSong = barInSong / 4;				 // 4-bar phrase index (0..7)
			int barInPhrase = barInSong % 4;				 // Bar within 4-bar phrase (0..3)
			int stepInPhrase = barInPhrase * 16 + stepInBar; // Step across the 4-bar phrase (0..63)
			int bar = barInPhrase;							 // Bar index within current 4-bar progression (0..3)

			// Motion dictates articulation & note length: calm shapes breathe longer; active shapes groove tighter
			float motionFactor = m_motionNorm;
			float noteLengthMult = 1.45f - 0.45f * motionFactor;

			// Swing + subtle deterministic micro-humanization delay (always >= 0 so timing stays sample-accurate)
			auto stepTimingDelay = [&](int sInBar, int salt, float humanJitterSec) -> float
			{
				float swing = ((sInBar % 2) == 1) ? (m_swingAmount * stepSec) : 0.0f;
				float human = (humanJitterSec > 0.0f) ? (stepHash(step, salt) * humanJitterSec) : 0.0f;
				return swing + human;
			};

			// -------------------------------------------------------------
			// Procedural Arrangement & Track Contrasts (32-Bar A/B Soundtrack Form)
			// -------------------------------------------------------------
			uint32_t arch = m_currentSong ? (m_currentSong->getFingerprint().structuralHash % 3) : 0;
			bool arrBass = true;
			bool arrPad = true;
			bool arrLead = true;
			bool arrDrums = true;

			switch (phraseInSong)
			{
				case 0: // Phrase 0 (Bars 1-4): Intro Groove (Lead rests; establishes vibe)
					arrLead = false;
					if (arch == 1)
					{
						// Ambient-First intro: floating chords only
						arrBass = false;
						arrDrums = false;
					}
					break;
				case 1: // Phrase 1 (Bars 5-8): Section A1 (Main Theme - Full Band)
					break;
				case 2: // Phrase 2 (Bars 9-12): Section A2 (Theme Answer & Variation)
					if (arch == 2)
					{
						arrPad = false; // Driving Minimalist drops pad for rhythmic space
					}
					break;
				case 3: // Phrase 3 (Bars 13-16): Groove Breather (Lead rests for 4 full bars)
					arrLead = false;
					if (arch == 1 && barInPhrase >= 2)
					{
						arrDrums = false;
					}
					break;
				case 4: // Phrase 4 (Bars 17-20): Section B Bridge (New Chord Progression & B-Motif)
					break;
				case 5: // Phrase 5 (Bars 21-24): Atmospheric Breakdown (Pads + Sparse Lead, No Drums)
					arrDrums = false;
					arrBass = (arch == 2);
					break;
				case 6: // Phrase 6 (Bars 25-28): Section A3 (Full Return with Cycle Variation)
					break;
				case 7: // Phrase 7 (Bars 29-32): Outro / Cool-Down (Lead rests, Drums wind down)
					arrLead = false;
					if (barInPhrase >= 2)
					{
						arrDrums = false;
					}
					break;
			}

			// Micro-arrangement: 1-beat cadence breath on last bar of breather/breakdown/outro
			if (barInPhrase == 3 && stepInBar >= 12 && (phraseInSong == 3 || phraseInSong == 5 || phraseInSong == 7))
			{
				arrDrums = false;
				arrBass = false;
			}

			// -------------------------------------------------------------
			// Dynamic Game Feedback Overrides (Surge & Duck)
			// -------------------------------------------------------------
			bool isDuckingActive = (m_duckTimer > 0.0f || m_ducking > 0.01f);
			bool isSurgeActive = (m_surgeTimer > 0.0f || m_surgeLevel > 0.08f);

			auto evaluateTrack = [&](MusicTrack track, bool userToggle, bool& arrGate) -> bool
			{
				TrackPlayState state;
				if (!userToggle)
				{
					state = TrackPlayState::Muted;
					arrGate = false;
				}
				else if (m_isDead && isTrackDead(track))
				{
					state = TrackPlayState::Dead;
					arrGate = false;
				}
				else if (track == MusicTrack::Lead && isDuckingActive)
				{
					state = TrackPlayState::Ducked;
					arrGate = false; // Duck ALWAYS kills lead wave completely
				}
				else if (isSurgeActive)
				{
					state = TrackPlayState::Surged;
					arrGate = true; // Surge forces ANY paused track ON (immediate drop/climax)
				}
				else if (!arrGate && !isDuckingActive)
				{
					state = TrackPlayState::Paused; // Paused by song structure
				}
				else
				{
					state = isDuckingActive ? TrackPlayState::Ducked : TrackPlayState::Playing;
				}
				m_trackPlayStates[static_cast<size_t>(track)] = state;
				return (state == TrackPlayState::Playing || state == TrackPlayState::Surged ||
						(state == TrackPlayState::Ducked && track != MusicTrack::Lead));
			};

			bool playBass = evaluateTrack(MusicTrack::Bass, m_tracks.bass, arrBass);
			bool playPad = evaluateTrack(MusicTrack::Pad, m_tracks.pad, arrPad);
			bool playLead = evaluateTrack(MusicTrack::Lead, m_tracks.lead, arrLead);
			bool playDrums = evaluateTrack(MusicTrack::Drums, m_tracks.drums, arrDrums);

			// -------------------------------------------------------------
			// Mode-Aware Diatonic Harmonic Foundation (Curated A1 / A2 / B / Outro Banks)
			// -------------------------------------------------------------
			const MusicalScale activeScale = m_currentSong->getScale();
			const int rootMidi = m_currentSong->getRootMidi();
			const ProgressionBank& progBank = selectProgressionBank(activeScale, m_progressionBank);

			int chordDegree = getChordForSectionBar(progBank, phraseInSong, bar);
			const int nextBarInSong = (barInSong + 1) % 32;
			const int nextChordDegree = getChordForSectionBar(progBank, nextBarInSong / 4, nextBarInSong % 4);

			// Occasional 2-chord harmonic turnaround push on Bar 3 Beat 3 -> propels smoothly into next phrase
			const bool hasTurnaroundPush =
				(barInPhrase == 3 && phraseInSong != 7 && (m_shapeParams.variation > 0.45f || (m_loopCycle % 2 == 1)));
			const bool isTurnaroundHalf = hasTurnaroundPush && (stepInBar >= 8);
			if (isTurnaroundHalf)
			{
				const bool minorLike =
					(activeScale == MusicalScale::NaturalMinor || activeScale == MusicalScale::PentatonicMinor ||
					 activeScale == MusicalScale::Dorian);
				int dominantDeg = (minorLike && chordDegree == 4) ? 6 : 4;
				if (chordDegree != dominantDeg)
				{
					chordDegree = dominantDeg;
				}
			}

			// Active chord tones in 7-note harmonic parent scale: Root (0), 3rd (2), 5th (4), 7th (6), 9th (8)
			const bool useSusColor = (!isTurnaroundHalf && m_visualTraits.hollowness > 0.50f && barInPhrase == 2 &&
									  chordDegree != 6 && activeScale != MusicalScale::Lydian);
			const int thirdOffset = useSusColor ? ((barInSong % 2 == 0) ? 1 : 3) : 2;
			// Prefer lush add9 on tonic/IV chords and rich 7ths on ii/iii/vi/V chords
			const int colorOffset =
				(chordDegree == 0 || chordDegree == 3) ? (((m_progressionBank + barInPhrase) % 2 == 0) ? 8 : 6) : 6;

			const int chordDegOffsets[4] = {0, thirdOffset, 4, colorOffset};
			int chordPitchClasses[4];
			for (int i = 0; i < 4; ++i)
			{
				int midi = getHarmonicDegreeMidi(rootMidi, activeScale, chordDegree + chordDegOffsets[i], 0);
				chordPitchClasses[i] = ((midi % 12) + 12) % 12;
			}

			// -------------------------------------------------------------
			// Beat-Quantized Surge Impact (Plays strictly on the beat grid)
			// -------------------------------------------------------------
			bool isQuarterBeat = (stepInBar % 4 == 0);
			bool isEighthBeat = (stepInBar % 2 == 0);

			if (isQuarterBeat && m_pendingSurgeImpact)
			{
				m_pendingSurgeImpact = false;
				m_surgeImpactCooldown = 2.5f;
				if (playDrums)
				{
					playNote(8800.0f, 0.30f + 0.16f * m_surgeLevel, 0.24f, 7, 0.0f, 12000.0f);
				}
			}

			// -------------------------------------------------------------
			// LAYER 1: GROOVE-AWARE MONO BASS LINE (Root / Fifth / Octave / Walking Passing Tones)
			// -------------------------------------------------------------
			if (playBass)
			{
				bool triggerBass = false;
				int bassNoteDeg = chordDegree;
				int bassOctave = -2;
				float bassBeats = 1.0f;
				float bassVelMult = 1.0f;

				if (m_ducking > 0.45f)
				{
					// Heavy danger: deep sustained pulse on beats 1 and 3
					triggerBass = (stepInBar == 0 || stepInBar == 8);
					bassBeats = 1.85f;
				}
				else if (m_grooveStyle == 1 || m_surgeLevel > 0.45f)
				{
					// Synthwave / Driving 8th-note groove with octave bounce & passing turnaround
					triggerBass = isEighthBeat;
					bassBeats = 0.48f;
					if (stepInBar == 0 || stepInBar == 8)
					{
						bassVelMult = 1.02f;
					}
					else if (stepInBar == 14 && nextChordDegree != chordDegree)
					{
						// Stepwise walking approach into next bar's root
						int diff = nextChordDegree - chordDegree;
						bassNoteDeg = nextChordDegree + ((diff > 0) ? -1 : 1);
						bassVelMult = 0.84f;
					}
					else
					{
						bool octavePop =
							(stepInBar == 6 || stepInBar == 10 || (m_surgeLevel > 0.55f && !isQuarterBeat));
						bassOctave = octavePop ? -1 : -2;
						bassVelMult = octavePop ? 0.80f : 0.72f;
					}
				}
				else if (m_grooveStyle == 2)
				{
					// Half-Time / Ambient: warm deep sustained foundation + gentle 5th/passing movement
					if (stepInBar == 0)
					{
						triggerBass = true;
						bassBeats = 2.6f;
						bassVelMult = 1.0f;
					}
					else if (stepInBar == 10 && m_shapeParams.bassWeight > 0.35f)
					{
						triggerBass = true;
						bassNoteDeg = chordDegree + 4; // Warm fifth lift
						bassBeats = 1.1f;
						bassVelMult = 0.78f;
					}
					else if (stepInBar == 14 && nextChordDegree != chordDegree && m_shapeParams.variation > 0.35f)
					{
						triggerBass = true;
						int diff = nextChordDegree - chordDegree;
						bassNoteDeg = nextChordDegree + ((diff > 0) ? -1 : 1);
						bassBeats = 0.55f;
						bassVelMult = 0.76f;
					}
				}
				else if (m_grooveStyle == 3)
				{
					// Syncopated Electro / Breakbeat pocket
					if (stepInBar == 0 || stepInBar == 6 || stepInBar == 10 || stepInBar == 14)
					{
						triggerBass = true;
						bassBeats = (stepInBar == 0) ? 1.35f : ((stepInBar == 6 || stepInBar == 10) ? 0.90f : 0.45f);
						if (stepInBar == 6)
						{
							bassOctave = -1;
							bassVelMult = 0.86f;
						}
						else if (stepInBar == 10)
						{
							bassNoteDeg = (barInPhrase % 2 == 1) ? (chordDegree + 4) : chordDegree;
							bassVelMult = 0.90f;
						}
						else if (stepInBar == 14 && nextChordDegree != chordDegree)
						{
							int diff = nextChordDegree - chordDegree;
							bassNoteDeg = nextChordDegree + ((diff > 0) ? -1 : 1);
							bassVelMult = 0.82f;
						}
					}
					else if (stepInBar == 3 && m_shapeParams.syncopation > 0.42f)
					{
						triggerBass = true;
						bassOctave = -1;
						bassBeats = 0.42f;
						bassVelMult = 0.74f;
					}
				}
				else
				{
					// Groove 0: Chill / Neo-Soul Pocket (beat 1, syncopated 2.5, beat 3.5, passing beat 4.5)
					if (stepInBar == 0)
					{
						triggerBass = true;
						bassBeats = 1.50f;
						bassVelMult = 1.0f;
					}
					else if (stepInBar == 6 && (m_shapeParams.syncopation > 0.25f || motionFactor > 0.25f))
					{
						triggerBass = true;
						bassNoteDeg = chordDegree + 4; // Fifth groove bounce
						bassBeats = 0.85f;
						bassVelMult = 0.82f;
					}
					else if (stepInBar == 10)
					{
						triggerBass = true;
						bassBeats = 0.95f;
						bassVelMult = 0.92f;
					}
					else if (stepInBar == 14 && (nextChordDegree != chordDegree || barInPhrase == 3))
					{
						triggerBass = true;
						int diff = nextChordDegree - chordDegree;
						bassNoteDeg = (nextChordDegree != chordDegree) ? (nextChordDegree + ((diff > 0) ? -1 : 1))
																	   : (chordDegree + 4);
						bassBeats = 0.50f;
						bassVelMult = 0.80f;
					}
				}

				// On harmonic turnaround half-bar, anchor beat 3 cleanly on the new turnaround root
				if (isTurnaroundHalf && stepInBar == 8)
				{
					triggerBass = true;
					bassNoteDeg = chordDegree;
					bassOctave = -2;
					bassBeats = 1.35f;
					bassVelMult = 0.95f;
				}

				if (triggerBass)
				{
					int midi = getHarmonicDegreeMidi(rootMidi, activeScale, bassNoteDeg, bassOctave) +
							   static_cast<int>(m_positivePitchOffset);
					// Keep bass cleanly in the warm, audible sub-to-low-mid register (MIDI 33 [A1] to 55 [G3])
					while (midi < 33)
						midi += 12;
					while (midi > 55)
						midi -= 12;

					float freq = m_currentSong->midiToFrequency(midi);
					if (m_ducking > 0.05f)
					{
						freq *= (1.0f - 0.018f * m_ducking);
					}
					if (m_detuneAmount > 0.001f)
					{
						freq *= (1.0f - m_detuneAmount * (step % 2 == 0 ? 1.0f : -1.0f));
					}

					float cutoff = (380.0f + 420.0f * m_shapeParams.bassWeight) * (1.0f + 0.85f * m_surgeLevel) *
								   (1.0f - 0.30f * m_ducking) * (0.85f + 0.25f * bassVelMult);
					cutoff = (std::max)(150.0f, cutoff);
					float dur = beatSec * bassBeats * (1.0f + 0.15f * m_ducking);
					float vel = (0.64f + 0.22f * m_shapeParams.bassWeight) * bassVelMult *
								(1.0f + 0.16f * m_surgeLevel) * (1.0f + 0.10f * m_ducking);

					// Mono legato bass: smoothly fade any ringing previous bass notes so low end stays crystal clear
					fadeVoicesByInstrument(1, 0.016f);

					float timingDelay = (stepInBar == 0) ? 0.0f : stepTimingDelay(stepInBar, 131, 0.003f);
					MusicVoice bassVoice = buildVoice(freq, vel, dur, 1, 0.0f, cutoff, 1.05f);
					bassVoice.startDelay = timingDelay;
					addVoice(bassVoice);

					// Clean sub-octave reinforcement only when fundamental is high enough to avoid muddy <30 Hz rumble
					if (midi >= 43 && (m_shapeParams.bassWeight > 0.28f || m_surgeLevel > 0.20f || m_ducking > 0.20f))
					{
						float subVel = vel * (0.42f + 0.20f * m_shapeParams.bassWeight + 0.18f * m_ducking);
						MusicVoice subVoice =
							buildVoice(freq * 0.5f, subVel, dur * 1.05f, 1, 0.0f,
									   (180.0f + 70.0f * m_surgeLevel) * (1.0f - 0.20f * m_ducking), 0.7071f);
						subVoice.waveType = WaveType::SoftSine;
						subVoice.filterEnvAmount = 0.0f;
						subVoice.startDelay = timingDelay;
						addVoice(subVoice);
					}
				}
			}

			// -------------------------------------------------------------
			// LAYER 2: VOICE-LED HARMONY & STRUMMED PADS (Lush Inversions & Extensions)
			// -------------------------------------------------------------
			if (playPad)
			{
				bool triggerMainChord = (stepInBar == 0) || (isTurnaroundHalf && stepInBar == 8);
				bool triggerCompStab = false;
				if (!triggerMainChord && stepInBar == 10 && !isDuckingActive &&
					(m_grooveStyle == 0 || m_grooveStyle == 3) &&
					(m_shapeParams.syncopation > 0.42f || m_surgeLevel > 0.35f))
				{
					triggerCompStab = (stepHash(step, 179) < 0.65f);
				}

				if (triggerMainChord || triggerCompStab)
				{
					int noteCount = 3;
					if (m_ducking > 0.40f)
					{
						noteCount = 2; // Open grounded fifths in danger
					}
					else if (m_shapeParams.harmonyRichness >= 0.48f || m_surgeLevel > 0.40f ||
							 activeScale == MusicalScale::Dorian || activeScale == MusicalScale::Lydian)
					{
						noteCount = 4; // Rich maj7 / m7 / add9 voicings
					}

					// Target warm piano/Rhodes mid-register window (B2..B4) cleanly separated from bass and lead
					int centerMidi = std::clamp(
						rootMidi - ((m_shapeParams.brightness > 0.72f || m_surgeLevel > 0.50f) ? 0 : 4), 53, 62);
					const int lowBound = centerMidi - 5;
					const int highBound = centerMidi + 9;

					int voicedMidi[4]{};
					int voicedCount = 0;

					// Build voice-led chord tones minimizing semitone movement from previous chord
					static constexpr int toneOrder[4] = {0, 2, 1, 3}; // Root, 5th, 3rd, 7th/9th
					for (int idx = 0; idx < noteCount; ++idx)
					{
						int tSlot = (noteCount == 2) ? ((idx == 0) ? 0 : 2) : toneOrder[idx];
						int pc = chordPitchClasses[tSlot];

						int bestMidi = lowBound;
						int bestCost = 9999;

						for (int cand = lowBound; cand <= highBound; ++cand)
						{
							if (((cand % 12) + 12) % 12 != pc)
							{
								continue;
							}
							bool duplicate = false;
							for (int k = 0; k < voicedCount; ++k)
							{
								if (voicedMidi[k] == cand)
								{
									duplicate = true;
									break;
								}
							}
							if (duplicate)
							{
								continue;
							}

							int cost = std::abs(cand - centerMidi);
							if (m_prevChordCount > 0)
							{
								int minPrevDist = 999;
								for (int p = 0; p < m_prevChordCount; ++p)
								{
									minPrevDist = (std::min)(minPrevDist, std::abs(cand - m_prevChordMidi[p]));
								}
								// Strongly prefer common tones and 1-2 semitone voice leading steps
								cost = minPrevDist * 3 + std::abs(cand - centerMidi) / 3;
							}

							if (cost < bestCost)
							{
								bestCost = cost;
								bestMidi = cand;
							}
						}
						voicedMidi[voicedCount++] = bestMidi + static_cast<int>(m_positivePitchOffset);
					}

					std::sort(voicedMidi, voicedMidi + voicedCount);
					// Avoid muddy minor-second friction in the bottom register
					for (int i = 0; i + 1 < voicedCount; ++i)
					{
						if (voicedMidi[i + 1] - voicedMidi[i] <= 1 && voicedMidi[i] < 57)
						{
							voicedMidi[i + 1] += 12;
						}
					}
					std::sort(voicedMidi, voicedMidi + voicedCount);

					if (triggerMainChord)
					{
						for (int i = 0; i < voicedCount; ++i)
						{
							m_prevChordMidi[i] = voicedMidi[i] - static_cast<int>(m_positivePitchOffset);
						}
						m_prevChordCount = voicedCount;
						m_chordStrumDir = -m_chordStrumDir;
					}

					// Hold main chords across the bar (or half-bar before a turnaround) so pads bloom & breathe
					float chordBeats = triggerCompStab ? 1.15f : (hasTurnaroundPush ? 2.0f : 3.75f);
					float dur = beatSec * chordBeats;
					float baseVel = (0.19f + 0.13f * m_shapeParams.harmonyRichness) * (1.0f + 0.18f * m_surgeLevel) *
									(triggerCompStab ? 0.58f : 1.0f);
					// Scale slightly by voice count so 4-note chords don't overpower 2-note fifths
					float vel = baseVel * (3.0f / std::sqrt(static_cast<float>((std::max)(1, voicedCount)) * 3.0f));
					float cutoff = (720.0f + 1350.0f * m_shapeParams.brightness + 1900.0f * m_surgeLevel) *
								   (1.0f - 0.35f * m_ducking);
					cutoff = (std::max)(220.0f, cutoff);

					static constexpr float widePans[4] = {-0.38f, -0.12f, 0.14f, 0.38f};
					const float strumStep = triggerCompStab ? 0.012f : 0.022f;

					for (int i = 0; i < voicedCount; ++i)
					{
						float freq = m_currentSong->midiToFrequency(voicedMidi[i]);
						if (m_ducking > 0.05f)
						{
							freq *= (1.0f - 0.012f * m_ducking);
						}
						// Gently emphasize top color voice so harmonic progression sings clearly
						float voiceVel = vel * ((i == voicedCount - 1) ? 1.08f : 0.96f);
						MusicVoice padVoice = buildVoice(freq, voiceVel, dur, 4, widePans[i], cutoff, 0.76f);
						if (triggerCompStab)
						{
							padVoice.attack = 0.028f;
							padVoice.hold = dur * 0.30f;
							padVoice.release = dur * 0.55f;
						}
						else
						{
							padVoice.attack = std::clamp(beatSec * 0.30f, 0.10f, 0.26f);
							padVoice.hold = dur * 0.72f;
							padVoice.release = std::clamp(beatSec * 0.95f, 0.35f, 0.85f);
						}
						int strumIdx = (m_chordStrumDir > 0) ? i : (voicedCount - 1 - i);
						padVoice.startDelay =
							static_cast<float>(strumIdx) * strumStep + stepTimingDelay(stepInBar, 211 + i * 7, 0.002f);
						addVoice(padVoice);
					}
				}
			}

			// -------------------------------------------------------------
			// LAYER 3: MOTIF-BASED EXPRESSIVE LEAD (A-A'-B-C Development + Portamento + Dynamics)
			// -------------------------------------------------------------
			if (playLead && !isDuckingActive)
			{
				LeadStyle style = getEffectiveLeadStyle();
				if (m_leadStyle == LeadStyle::Auto)
				{
					if (phraseInSong == 5)
					{
						style = LeadStyle::LyricalSinging; // Floating vocal melody in Breakdown
					}
					else if (phraseInSong == 4)
					{
						style =
							(style == LeadStyle::RepeatingHook) ? LeadStyle::ChordArpeggio : LeadStyle::LyricalSinging;
					}
				}

				const uint32_t songSeed =
					m_currentSong ? (m_currentSong->getFingerprint().structuralHash & 0xFFFFu) : 1337u;
				const int sectionVariant = (phraseInSong / 2) + m_loopCycle * 3;

				// Build allowable vocal-register MIDI notes in the active song scale (A3 [57] to F5 [77])
				int scaleMidis[24]{};
				int scaleMidiCount = 0;
				for (int d = -12; d <= 24 && scaleMidiCount < 24; ++d)
				{
					int m = m_currentSong->getScaleDegreeMidi(d, 0);
					if (m >= 57 && m <= 77)
					{
						if (scaleMidiCount == 0 || scaleMidis[scaleMidiCount - 1] != m)
						{
							scaleMidis[scaleMidiCount++] = m;
						}
					}
				}

				auto findNearestScaleIdx = [&](int targetMidi) -> int
				{
					int bestIdx = 0;
					int bestDist = 999;
					for (int i = 0; i < scaleMidiCount; ++i)
					{
						int d = std::abs(scaleMidis[i] - targetMidi);
						if (d < bestDist)
						{
							bestDist = d;
							bestIdx = i;
						}
					}
					return bestIdx;
				};

				auto snapMidiToChordInScale = [&](int rawMidi, bool allowNine) -> int
				{
					int bestMidi = std::clamp(rawMidi, 57, 77);
					int bestDist = 999;
					const int maxTones = allowNine ? 4 : 3;
					for (int i = 0; i < scaleMidiCount; ++i)
					{
						int cand = scaleMidis[i];
						int pc = ((cand % 12) + 12) % 12;
						bool isChordTone = false;
						for (int t = 0; t < maxTones; ++t)
						{
							if (chordPitchClasses[t] == pc)
							{
								isChordTone = true;
								break;
							}
						}
						if (!isChordTone)
							continue;
						int dist = std::abs(cand - rawMidi);
						if (dist < bestDist)
						{
							bestDist = dist;
							bestMidi = cand;
						}
					}
					return bestMidi;
				};

				// Phrase-level musical dynamics arch (builds naturally toward Bar 2 climax, eases into Bar 3 cadence)
				static constexpr float phraseDynArc[4] = {0.93f, 0.98f, 1.12f, 0.88f};
				const float phraseDyn = phraseDynArc[barInPhrase];

				constexpr float PI = 3.14159265358979323846f;
				float phraseTheta = (static_cast<float>(stepInPhrase) / 64.0f) * 2.0f * PI +
									static_cast<float>((phraseInSong / 2) + m_loopCycle) * (0.25f * PI);

				bool triggerLead = false;
				int targetMidi = rootMidi;
				float noteBeats = 0.50f;
				float velMult = 1.0f;
				bool preferLegato = false;
				bool isSingingSustain = false;

				if (style == LeadStyle::ChordArpeggio)
				{
					// Style 2: Hypnotic Chord-Tone + 9th Arpeggiator with Polyrhythmic Patterns & Phrase Sweep
					if ((barInPhrase == 1 && stepInBar >= 12) || (barInPhrase == 3 && stepInBar >= 8))
					{
						triggerLead = false; // Phrase breathing windows
					}
					else if (isEighthBeat)
					{
						float restChance = (stepInBar == 6 || stepInBar == 14) ? 0.25f : 0.08f;
						int arpKey = stepInPhrase + static_cast<int>(songSeed % 97u) + sectionVariant * 17;
						triggerLead = (stepInBar == 0) || (stepHash(arpKey, 503) >= restChance);
					}
					else if ((stepInBar % 4 == 3) && (m_surgeLevel > 0.25f || m_shapeParams.melodyDensity > 0.58f))
					{
						triggerLead = (stepHash(stepInPhrase + static_cast<int>(songSeed % 67u), 509) <
									   (0.28f + 0.42f * m_surgeLevel));
					}

					if (triggerLead)
					{
						// 5-tone chord palette: Root, 3rd, 5th, 7th/9th, Octave
						int arpMidis[5];
						int baseChordRootMidi = getHarmonicDegreeMidi(rootMidi, activeScale, chordDegree, 0);
						while (baseChordRootMidi > 66)
							baseChordRootMidi -= 12;
						while (baseChordRootMidi < 55)
							baseChordRootMidi += 12;

						for (int t = 0; t < 4; ++t)
						{
							int raw = getHarmonicDegreeMidi(rootMidi, activeScale, chordDegree + chordDegOffsets[t], 0);
							while (raw < baseChordRootMidi)
								raw += 12;
							while (raw > baseChordRootMidi + 15)
								raw -= 12;
							arpMidis[t] = snapMidiToChordInScale(raw, true);
						}
						arpMidis[4] = std::clamp(arpMidis[0] + 12, 57, 77);
						std::sort(arpMidis, arpMidis + 5);

						int patternType = static_cast<int>((songSeed + static_cast<uint32_t>(phraseInSong)) % 4u);
						int idx = 0;
						int eighthSlot = stepInBar / 2;
						if (patternType == 0)
						{
							idx = eighthSlot % 5; // Ascending 5-note polymeter over 8ths
						}
						else if (patternType == 1)
						{
							idx = 4 - (eighthSlot % 5); // Descending cascade
						}
						else if (patternType == 2)
						{
							static constexpr int broken[8] = {0, 2, 1, 3, 2, 4, 3, 1};
							idx = broken[eighthSlot % 8];
						}
						else
						{
							// Hypnotic 3-note polyrhythm across 4/4 (shifts accent every beat!)
							idx = (stepInPhrase / 2) % 3 + ((barInPhrase == 2) ? 2 : 1);
							idx = std::clamp(idx, 0, 4);
						}

						targetMidi = arpMidis[idx];
						if (barInPhrase == 3 && stepInBar == 0)
						{
							targetMidi = snapMidiToChordInScale(rootMidi + 12, false);
							noteBeats = 1.65f;
							isSingingSustain = true;
						}
						else
						{
							noteBeats = isEighthBeat ? 0.52f : 0.25f;
						}
						velMult = (stepInBar % 4 == 0) ? 1.02f : (isEighthBeat ? 0.84f : 0.66f);
						velMult *= phraseDyn;
					}
				}
				else if (style == LeadStyle::LyricalSinging)
				{
					// Style 3: Expressive Vocal Melody (Sustained Notes + Approach Steps + Legato Glide)
					const bool hasApproachStep =
						(stepInBar == 14 && barInPhrase < 3 && m_shapeParams.variation > 0.30f);
					if (stepInBar == 0)
					{
						triggerLead = true;
						noteBeats = (barInPhrase == 3) ? 2.60f : 1.85f;
						velMult = 1.02f * phraseDyn;
						isSingingSustain = true;
						preferLegato = true;
					}
					else if (stepInBar == 6 && barInPhrase != 3)
					{
						triggerLead = (stepHash(barInPhrase + sectionVariant * 7 + static_cast<int>(songSeed % 53u),
												601) < 0.78f);
						noteBeats = 1.35f;
						velMult = 0.86f * phraseDyn;
						isSingingSustain = true;
						preferLegato = true;
					}
					else if (stepInBar == 10 && barInPhrase == 2)
					{
						triggerLead = true;
						noteBeats = 1.40f;
						velMult = 1.06f * phraseDyn; // Climactic singing high note
						isSingingSustain = true;
						preferLegato = true;
					}
					else if (hasApproachStep)
					{
						// Soft stepwise anticipation leading into the next bar's downbeat
						triggerLead = (stepHash(barInSong + static_cast<int>(songSeed % 41u), 613) < 0.55f);
						noteBeats = 0.50f;
						velMult = 0.68f * phraseDyn;
						preferLegato = true;
					}

					if (triggerLead && scaleMidiCount > 0)
					{
						int anchorMidi = getHarmonicDegreeMidi(rootMidi, activeScale, chordDegree, 0);
						while (anchorMidi < 60)
							anchorMidi += 12;
						while (anchorMidi > 72)
							anchorMidi -= 12;

						if (barInPhrase == 3 && stepInBar == 0)
						{
							// Warm singing resolution on tonic or chord 3rd
							int resMidi = (phraseInSong == 4 || phraseInSong == 5) ? anchorMidi : rootMidi;
							targetMidi = snapMidiToChordInScale(resMidi + 12, false);
						}
						else if (hasApproachStep)
						{
							int nextAnchor = getHarmonicDegreeMidi(rootMidi, activeScale, nextChordDegree, 0);
							while (nextAnchor < 60)
								nextAnchor += 12;
							while (nextAnchor > 72)
								nextAnchor -= 12;
							int nextIdx = findNearestScaleIdx(nextAnchor);
							int appIdx = std::clamp(nextIdx - 1, 0, scaleMidiCount - 1);
							targetMidi = scaleMidis[appIdx];
						}
						else
						{
							// Smooth melodic contour around previous singing note (preferring 3rd, 5th, 9th)
							int climb = (barInPhrase == 2) ? 4 : ((barInPhrase == 1) ? 2 : 0);
							int desired = anchorMidi + climb + ((stepInBar == 6) ? 2 : 0);
							if (m_lastLeadMidi > 0)
							{
								desired = (desired + m_lastLeadMidi) / 2 + ((barInPhrase == 2) ? 3 : 0);
							}
							targetMidi = snapMidiToChordInScale(desired, true);
							if (targetMidi == m_lastLeadMidi && scaleMidiCount > 2)
							{
								int idx = findNearestScaleIdx(targetMidi);
								int nudged = std::clamp(idx + ((barInPhrase == 2) ? 1 : -1), 0, scaleMidiCount - 1);
								targetMidi = snapMidiToChordInScale(scaleMidis[nudged], true);
							}
						}
					}
				}
				else
				{
					// Style 1 (Default): True Motif-Based 4-Bar Story (A -> A' Answer -> B Climax -> C Resolution +
					// Pickup)
					const SongMotif& motif = (phraseInSong == 4 || phraseInSong == 5) ? m_motifB : m_motifA;
					const bool useSuspensionCadence =
						(barInPhrase == 3 && (m_shapeParams.variation > 0.34f || (m_loopCycle % 2 == 1)));

					bool isPickupNote = false;
					bool isSuspensionResolve = false;

					if (barInPhrase == 3)
					{
						if (stepInBar == 0)
						{
							triggerLead = true;
							noteBeats = useSuspensionCadence ? 1.05f : 2.15f;
							velMult = 0.98f * phraseDyn;
							isSingingSustain = true;
						}
						else if (useSuspensionCadence && stepInBar == 4)
						{
							// Expressive 4->3 or 9->1 suspension resolving cleanly on Beat 2!
							triggerLead = true;
							isSuspensionResolve = true;
							noteBeats = 1.65f;
							velMult = 0.84f * phraseDyn;
							isSingingSustain = true;
							preferLegato = true;
						}
						else if (motif.hasPickup && (stepInBar == 12 || stepInBar == 14))
						{
							// Gentle anacrusis pickup leading back into Bar 0 of the next phrase
							bool playPickup = (stepInBar == 14) || ((songSeed & 1u) != 0u);
							if (playPickup)
							{
								triggerLead = true;
								isPickupNote = true;
								noteBeats = 0.45f;
								velMult = (stepInBar == 12) ? 0.66f : 0.78f;
								preferLegato = true;
							}
						}
					}
					else if (barInPhrase == 1)
					{
						// Bar 1 (A' Answer): Repeats Motif A's rhythmic cell through beat 3, then breathes
						if (stepInBar <= 10 && motif.rhythmMask[stepInBar])
						{
							triggerLead = true;
							noteBeats = motif.noteBeats[stepInBar];
							velMult = (motif.accentMask[stepInBar] ? 1.0f : 0.82f) * phraseDyn;
						}
					}
					else if (barInPhrase == 2)
					{
						// Bar 2 (B Development / Peak): Lifts the motif + subtle cycle ornament
						if (motif.rhythmMask[stepInBar])
						{
							triggerLead = true;
							noteBeats = motif.noteBeats[stepInBar];
							velMult = (motif.accentMask[stepInBar] ? 1.08f : 0.88f) * phraseDyn;
						}
						else if (stepInBar == 14 && (m_loopCycle % 2 == 1 || m_surgeLevel > 0.30f))
						{
							triggerLead = true;
							noteBeats = 0.44f;
							velMult = 0.76f * phraseDyn;
							preferLegato = true;
						}
					}
					else
					{
						// Bar 0 (A Statement): Plays the song's signature motif cleanly
						if (motif.rhythmMask[stepInBar])
						{
							triggerLead = true;
							noteBeats = motif.noteBeats[stepInBar];
							velMult = (motif.accentMask[stepInBar] ? 1.02f : 0.82f) * phraseDyn;
						}
					}

					if (triggerLead && scaleMidiCount > 0)
					{
						// Find the active chord anchor inside the song's vocal scale
						int chordRootMidi = getHarmonicDegreeMidi(rootMidi, activeScale, chordDegree, 0);
						while (chordRootMidi < 60)
							chordRootMidi += 12;
						while (chordRootMidi > 71)
							chordRootMidi -= 12;
						int anchorScaleIdx = findNearestScaleIdx(chordRootMidi);

						if (barInPhrase == 3 && stepInBar == 0)
						{
							int homeMidi = (phraseInSong == 4 || phraseInSong == 5) ? chordRootMidi : rootMidi;
							while (homeMidi < 60)
								homeMidi += 12;
							while (homeMidi > 72)
								homeMidi -= 12;
							int resTarget = snapMidiToChordInScale(homeMidi, false);
							if (useSuspensionCadence)
							{
								// Start 1 scale degree ABOVE the resolution note (classic 9->1 or 4->3 suspension!)
								int rIdx = findNearestScaleIdx(resTarget);
								targetMidi = scaleMidis[std::clamp(rIdx + 1, 0, scaleMidiCount - 1)];
							}
							else
							{
								targetMidi = resTarget;
							}
						}
						else if (isSuspensionResolve)
						{
							// Step softly down 1 scale degree to resolve the suspension!
							int prevIdx = findNearestScaleIdx(m_lastLeadMidi > 0 ? m_lastLeadMidi : chordRootMidi);
							int resolved = scaleMidis[std::clamp(prevIdx - 1, 0, scaleMidiCount - 1)];
							targetMidi = snapMidiToChordInScale(resolved, false);
						}
						else if (isPickupNote)
						{
							int nextRootMidi = getHarmonicDegreeMidi(rootMidi, activeScale, nextChordDegree, 0);
							while (nextRootMidi < 60)
								nextRootMidi += 12;
							while (nextRootMidi > 71)
								nextRootMidi -= 12;
							int nextIdx = findNearestScaleIdx(nextRootMidi);
							int offset = (stepInBar == 12) ? (motif.pickupOffset * 2) : motif.pickupOffset;
							targetMidi = scaleMidis[std::clamp(nextIdx + offset, 0, scaleMidiCount - 1)];
						}
						else
						{
							int motifOff = static_cast<int>(motif.contourOffsets[stepInBar]);
							// Bar 1 answers gently; Bar 2 climbs higher for story climax; Loop cycles evolve subtly
							int phraseShift = (barInPhrase == 2) ? 2 : ((barInPhrase == 1 && stepInBar >= 6) ? 1 : 0);
							int cycleShift = ((m_loopCycle % 2 == 1) && barInPhrase == 2 && stepInBar >= 6) ? 1 : 0;

							int desiredIdx =
								std::clamp(anchorScaleIdx + motifOff + phraseShift + cycleShift, 0, scaleMidiCount - 1);

							// Apply Narmour gap-fill on live ornaments/variations
							if (std::abs(m_melodyLastInterval) >= 3 && stepInBar != 0)
							{
								int prevIdx = findNearestScaleIdx(m_lastLeadMidi > 0 ? m_lastLeadMidi : chordRootMidi);
								int gapFillDir = (m_melodyLastInterval > 0) ? -1 : 1;
								desiredIdx = std::clamp(prevIdx + gapFillDir, 0, scaleMidiCount - 1);
							}

							int rawMidi = scaleMidis[desiredIdx];
							// Strong beats anchor onto chord tones or 9th; offbeats flow freely through the scale
							if (stepInBar == 0 || stepInBar == 8)
							{
								targetMidi = snapMidiToChordInScale(rawMidi, true);
							}
							else
							{
								targetMidi = rawMidi;
							}
							preferLegato = (noteBeats >= 0.65f);
						}
					}
				}

				if (triggerLead)
				{
					int midi = targetMidi + static_cast<int>(m_positivePitchOffset);
					// Lift slightly into upper vocal shimmer on bright/surging Bar 2 climaxes
					if (barInPhrase == 2 && m_surgeLevel > 0.35f && midi <= 67 && style != LeadStyle::LyricalSinging)
					{
						midi += 12;
					}
					while (midi > 79)
						midi -= 12;
					while (midi < 57)
						midi += 12;

					float freq = m_currentSong->midiToFrequency(midi);
					if (m_detuneAmount > 0.001f)
					{
						freq *= (1.0f - m_detuneAmount * (step % 2 == 0 ? 1.0f : -1.0f));
					}

					// Velocity + subtle humanization
					float humanVel = 0.94f + 0.12f * stepHash(step, 577);
					float baseVel = (0.28f + 0.12f * m_shapeParams.melodyDensity) * (1.0f + 0.20f * m_surgeLevel);
					float vel = baseVel * velMult * humanVel;

					// Velocity-to-brightness mapping + gentle phrase filter sweep
					float phraseFilterLift = 0.88f + 0.26f * std::sin((static_cast<float>(stepInPhrase) / 64.0f) * PI);
					float cutoff = (1100.0f + 1500.0f * m_shapeParams.brightness) * (0.78f + 0.42f * velMult) *
								   phraseFilterLift * (1.0f + 0.40f * m_surgeLevel);
					cutoff = std::clamp(cutoff, 750.0f, 6400.0f);

					float dur = beatSec * noteBeats * noteLengthMult;
					float pan = 0.18f * std::sin(phraseTheta);

					MusicVoice leadVoice = buildVoice(freq, vel, dur, 0, pan, cutoff, -1.0f);
					if (isSingingSustain)
					{
						leadVoice.attack = 0.020f;
						leadVoice.hold = dur * 0.62f;
						leadVoice.sustainLevel = 0.68f;
						leadVoice.release = (std::max)(0.24f, dur * 0.42f);
						leadVoice.reverbSend = 0.42f;
						leadVoice.delaySend = 0.30f;
					}

					// Expressive legato portamento glide when moving smoothly from a recent lead note
					int stepsSinceLast =
						(step >= m_lastLeadStep) ? (step - m_lastLeadStep) : (step + 512 - m_lastLeadStep);
					int semiDist = (m_lastLeadMidi > 0) ? std::abs(midi - m_lastLeadMidi) : 99;
					if (m_lastLeadFreq > 20.0f && stepsSinceLast <= 6 && semiDist >= 1 && semiDist <= 7 &&
						(preferLegato || style == LeadStyle::LyricalSinging || semiDist <= 3))
					{
						leadVoice.startFrequency = m_lastLeadFreq;
						leadVoice.glideTime = (style == LeadStyle::LyricalSinging) ? 0.068f : 0.034f;
						fadeVoicesByInstrument(0, 0.022f); // Clean mono-legato transition
					}

					// Modulate FM/Wavefolder richness slightly by velocity
					if (leadVoice.waveType == WaveType::FMPluck || leadVoice.waveType == WaveType::Wavefolder)
					{
						leadVoice.waveParam *= std::clamp(0.75f + 0.35f * velMult, 0.60f, 1.35f);
					}

					leadVoice.startDelay = stepTimingDelay(stepInBar, 587, 0.0045f);
					addVoice(leadVoice);

					if (m_lastLeadMidi > 0 && scaleMidiCount > 0)
					{
						m_melodyLastInterval = findNearestScaleIdx(midi) - findNearestScaleIdx(m_lastLeadMidi);
					}
					else
					{
						m_melodyLastInterval = 0;
					}
					m_melodyDegree = scaleMidiCount > 0 ? findNearestScaleIdx(midi) : 0;
					m_lastLeadStep = step;
					m_lastLeadFreq = freq;
					m_lastLeadMidi = midi;
				}
			}

			// -------------------------------------------------------------
			// LAYER 4: GROOVE-ARCHETYPE PERCUSSION + PHRASE FILLS & SWING
			// -------------------------------------------------------------
			if (playDrums)
			{
				float effPercEnergy = m_shapeParams.percEnergy * (0.35f + 0.65f * motionFactor);
				if (m_surgeLevel > 0.05f)
				{
					effPercEnergy = std::clamp(effPercEnergy + m_surgeLevel * 0.50f, 0.0f, 1.0f);
				}

				const bool isPhraseFillZone = (barInPhrase == 3 && stepInBar >= 12 && !isDuckingActive &&
											   (phraseInSong == 0 || phraseInSong == 1 || phraseInSong == 2 ||
												phraseInSong == 4 || phraseInSong == 6));

				// --- KICK ---
				bool triggerKick = false;
				float kickVelMult = 1.0f;
				if (m_ducking > 0.45f)
				{
					triggerKick = (stepInBar == 0 || stepInBar == 8);
				}
				else if (m_surgeLevel > 0.45f)
				{
					triggerKick = isQuarterBeat; // Driving 4-on-the-floor climax
				}
				else
				{
					switch (m_grooveStyle)
					{
						case 1: // Synthwave / Driving
							triggerKick = (stepInBar == 0 || stepInBar == 8 ||
										   (effPercEnergy > 0.50f && (stepInBar == 4 || stepInBar == 12)) ||
										   (effPercEnergy > 0.62f && stepInBar == 14));
							break;
						case 2: // Half-Time / Atmospheric
							triggerKick = (stepInBar == 0 || stepInBar == 10 ||
										   (barInPhrase % 2 == 1 && stepInBar == 6 && effPercEnergy > 0.35f));
							break;
						case 3: // Syncopated Electro / Breakbeat
							triggerKick = (stepInBar == 0 || stepInBar == 6 || stepInBar == 10 ||
										   (effPercEnergy > 0.60f && stepInBar == 14));
							break;
						case 0: // Chill / Boom-Bap Pocket
						default:
							triggerKick = (stepInBar == 0 || stepInBar == 7 || stepInBar == 10);
							if (stepInBar == 7)
							{
								kickVelMult = 0.78f; // Soft pickup kick before beat 3
							}
							break;
					}
				}

				if (triggerKick && !isPhraseFillZone)
				{
					float kickVel = (0.76f + 0.20f * effPercEnergy) * kickVelMult * (1.0f + 0.15f * m_surgeLevel) *
									(1.0f + 0.12f * m_ducking);
					float kickCutoff = (520.0f + 260.0f * m_surgeLevel) * (1.0f - 0.20f * m_ducking);
					float kickPitch = (m_ducking > 0.35f) ? 46.0f : 56.0f;
					MusicVoice kick =
						buildVoice(kickPitch, kickVel, 0.32f * (1.0f + 0.18f * m_ducking), 5, 0.0f, kickCutoff, -1.0f);
					kick.startDelay = (stepInBar == 0) ? 0.0f : stepTimingDelay(stepInBar, 701, 0.002f);
					addVoice(kick);
				}

				// --- SNARE & PHRASE FILLS ---
				bool triggerSnare = false;
				float snareVelMult = 1.0f;
				float snarePitch = 178.0f;

				if (m_ducking > 0.45f)
				{
					triggerSnare = (stepInBar == 12);
				}
				else if (isPhraseFillZone)
				{
					// Tasteful descending tom/snare fill on Beat 4 of phrase end leading into next section!
					if (stepInBar == 12 || stepInBar == 14 || stepInBar == 15)
					{
						triggerSnare = true;
						snareVelMult = (stepInBar == 12) ? 0.82f : ((stepInBar == 14) ? 0.90f : 1.04f);
						snarePitch = (stepInBar == 12) ? 205.0f : ((stepInBar == 14) ? 168.0f : 138.0f);
					}
				}
				else if (m_grooveStyle == 2)
				{
					// Half-time spacious backbeat on Beat 3
					triggerSnare = (stepInBar == 8);
					snareVelMult = 1.05f;
					if (!triggerSnare && stepInBar == 15 && effPercEnergy > 0.40f)
					{
						triggerSnare = true;
						snareVelMult = 0.38f; // Whisper ghost snare
					}
				}
				else
				{
					triggerSnare = (stepInBar == 4 || stepInBar == 12);
					// Pocket ghost snares on off-beat 16ths add huge human groove
					if (!triggerSnare && (m_grooveStyle == 0 || m_grooveStyle == 3) &&
						(stepInBar == 9 || stepInBar == 15) &&
						(effPercEnergy > 0.32f || m_shapeParams.syncopation > 0.38f))
					{
						if (stepHash(step, 743) < 0.55f)
						{
							triggerSnare = true;
							snareVelMult = 0.34f; // Subtle ghost note!
						}
					}
				}

				if (triggerSnare)
				{
					float humanVel = 0.94f + 0.12f * stepHash(step, 757);
					float snareVel = (0.50f + 0.22f * effPercEnergy) * snareVelMult * humanVel *
									 (1.0f + 0.16f * m_surgeLevel) * (1.0f - 0.30f * m_ducking);
					float snareCutoff = (4400.0f + 2200.0f * m_surgeLevel) * (1.0f - 0.30f * m_ducking);
					float snareDur = (snareVelMult < 0.5f) ? 0.09f : ((m_grooveStyle == 2) ? 0.24f : 0.17f);
					MusicVoice snare = buildVoice(snarePitch, snareVel, snareDur, 6, 0.0f, snareCutoff, -1.0f);
					if (m_grooveStyle == 2)
					{
						snare.reverbSend = 0.42f; // Lush spacious half-time snare
					}
					snare.startDelay = stepTimingDelay(stepInBar, 761, 0.004f);
					addVoice(snare);
				}

				// --- HI-HAT (Swung, Humanized, Airy High-Passed) ---
				bool triggerHiHat = false;
				if (m_ducking > 0.45f)
				{
					triggerHiHat = isQuarterBeat;
				}
				else if (m_grooveStyle == 2 && m_surgeLevel < 0.30f)
				{
					// Half-time ambient: spacious 8th shimmer with rests
					triggerHiHat = isEighthBeat && (stepInBar != 6 && stepInBar != 12);
				}
				else
				{
					triggerHiHat = isEighthBeat;
					if (!triggerHiHat && m_surgeLevel > 0.28f)
					{
						triggerHiHat = true; // Continuous 16th drive during Surge
					}
					else if (!triggerHiHat && (m_grooveStyle == 3 || effPercEnergy > 0.62f) &&
							 (stepHash(step, 809) < 0.42f))
					{
						triggerHiHat = true; // Swung ghost 16th ticks
					}
				}

				if (triggerHiHat)
				{
					bool openHat = ((stepInBar == 14 && !isPhraseFillZone) ||
									(stepInBar % 4 == 2 && (effPercEnergy > 0.55f || m_surgeLevel > 0.25f)));
					float decay = openHat ? 0.14f : 0.038f;
					float pan = (step % 2 == 0) ? 0.18f : -0.18f;
					float cutoff = (7200.0f + 2600.0f * m_shapeParams.brightness + 2600.0f * m_surgeLevel) *
								   (1.0f - 0.38f * m_ducking);
					// Natural groove accents: strong 8ths > off-beat 8ths > whisper 16ths
					float accent = isQuarterBeat ? 1.05f : (isEighthBeat ? 0.80f : 0.48f);
					float humanVel = 0.88f + 0.22f * stepHash(step, 823);
					float vel = (openHat ? 0.22f : 0.16f) * accent * humanVel * (0.62f + 0.38f * effPercEnergy) *
								(1.0f + 0.18f * m_surgeLevel) * (1.0f - 0.40f * m_ducking);

					MusicVoice hat = buildVoice(8200.0f, vel, decay, 7, pan, cutoff, -1.0f);
					hat.startDelay = stepTimingDelay(stepInBar, 829, 0.005f);
					addVoice(hat);
				}
			}
		}

		void SdfMusicEngine::setInstrumentWaveType(Instrument instrument, WaveType waveType)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			switch (instrument)
			{
				case Instrument::Lead:
					m_rack.lead = waveType;
					break;
				case Instrument::Bass:
					m_rack.bass = waveType;
					break;
				case Instrument::Pad:
					m_rack.pad = waveType;
					break;
				default:
					break;
			}
		}

		WaveType SdfMusicEngine::getInstrumentWaveType(Instrument instrument) const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			switch (instrument)
			{
				case Instrument::Lead:
					return m_rack.lead;
				case Instrument::Bass:
					return m_rack.bass;
				case Instrument::Pad:
					return m_rack.pad;
				default:
					return WaveType::SoftSine;
			}
		}

		void SdfMusicEngine::playNote(float freq, float amp, float durationSec, Instrument instrument, float pan,
									  float filterCutoff, float filterQ)
		{
			playNote(freq, amp, durationSec, static_cast<int>(instrument), pan, filterCutoff, filterQ);
		}

		void SdfMusicEngine::playNote(int midiNote, float amp, float durationSec, Instrument instrument, float pan,
									  float filterCutoff, float filterQ)
		{
			float freq = midiToFrequency(midiNote);
			playNote(freq, amp, durationSec, static_cast<int>(instrument), pan, filterCutoff, filterQ);
		}

		void SdfMusicEngine::fadeVoicesByInstrument(int instrument, float fadeDurationSec)
		{
			const float invDur = 1.0f / (std::max)(fadeDurationSec, 0.002f);
			for (auto& voice : m_activeVoices)
			{
				if (!voice.finished && voice.instrument == instrument)
				{
					voice.fadeRate = (std::max)(voice.fadeRate, (std::max)(voice.fadeGain, 0.01f) * invDur);
				}
			}
		}

		void SdfMusicEngine::addVoice(MusicVoice newVoice)
		{
			if (newVoice.amplitude <= 0.001f)
			{
				return;
			}

			// Kick drum triggers smooth sidechain envelope so pads & bass breathe with the groove
			if (newVoice.instrument == 5)
			{
				const float kickPunch = std::clamp(newVoice.amplitude * 1.35f, 0.35f, 1.0f);
				m_sidechainEnv = (std::max)(m_sidechainEnv, kickPunch);
			}

			if (m_activeVoices.size() >= MAX_MUSIC_VOICES)
			{
				size_t victimIdx = 0;
				float minAmp = 1e9f;
				for (size_t i = 0; i < m_activeVoices.size(); ++i)
				{
					const auto& v = m_activeVoices[i];
					float curAmp = v.amplitude * computeVoiceEnvelope(v, v.time) * v.fadeGain;
					// Prefer stealing voices already fading out
					if (v.fadeRate > 0.0f)
					{
						curAmp *= 0.25f;
					}
					if (curAmp < minAmp)
					{
						minAmp = curAmp;
						victimIdx = i;
					}
				}
				if (newVoice.amplitude > minAmp * 0.45f)
				{
					m_activeVoices[victimIdx] = newVoice;
				}
				return;
			}

			m_activeVoices.push_back(newVoice);
		}

		MusicVoice SdfMusicEngine::buildVoice(float freq, float amp, float durationSec, int instrument, float pan,
											  float filterCutoff, float filterQ) const
		{
			MusicVoice newVoice;
			// Lead is strictly killed during ducking
			if (instrument == 0 && (m_duckTimer > 0.0f || m_ducking > 0.01f))
				return newVoice;

			// UI feedback (instruments 8, 9) bypasses music ducking and shape fill volume scaling
			float masterAmp = 0.0f;
			if (instrument == 8 || instrument == 9)
			{
				masterAmp = amp * (m_volume > 0.01f ? m_volume : 0.65f);
			}
			else
			{
				float duckMult = (std::max)(0.65f, 1.0f - m_ducking * 0.22f);
				float surgeAmpBoost = 1.0f + 0.15f * m_surgeLevel;
				float fillMult = (m_volumeFromFill > 0.01f) ? m_volumeFromFill : 0.65f;
				float vol = (m_volume > 0.01f) ? m_volume : 0.65f;
				float trackVol = 1.0f;
				if (instrument == 0)
					trackVol = m_trackVolumes.lead;
				else if (instrument == 1)
					trackVol = m_trackVolumes.bass;
				else if (instrument == 4)
					trackVol = m_trackVolumes.pad;
				else if (instrument == 5 || instrument == 6 || instrument == 7)
					trackVol = m_trackVolumes.drums;
				masterAmp = amp * vol * fillMult * duckMult * surgeAmpBoost * trackVol;
			}

			if (masterAmp <= 0.001f)
				return newVoice;

			// Constant-power panning: [-1, +1] -> left/right gains
			float panNorm = std::clamp((pan + 1.0f) * 0.5f, 0.0f, 1.0f);
			float leftGain = std::cos(panNorm * 1.5707963f);
			float rightGain = std::sin(panNorm * 1.5707963f);

			const float clampedDur = (std::max)(0.02f, durationSec);

			newVoice.frequency = freq;
			newVoice.startFrequency = freq;
			newVoice.glideTime = 0.0f;
			newVoice.amplitude = masterAmp;
			newVoice.time = 0.0f;
			newVoice.phase = 0.0f;
			newVoice.phase2 = 0.23f; // Slight phase offset avoids unison cancellation on attack
			newVoice.finished = false;
			newVoice.instrument = instrument;
			newVoice.leftGain = leftGain;
			newVoice.rightGain = rightGain;
			newVoice.filterCutoff = (instrument == 8 || instrument == 9)
										? filterCutoff
										: (std::min)(filterCutoff, m_concussionFilterCutoff);
			newVoice.filterQ = (filterQ > 0.0f) ? filterQ : ((instrument == 0) ? 1.35f : 0.7071f);
			newVoice.filterMode = FilterMode::LowPass;
			newVoice.filterS1 = 0.0f;
			newVoice.filterS2 = 0.0f;
			newVoice.filterS1R = 0.0f;
			newVoice.filterS2R = 0.0f;
			newVoice.rngState =
				static_cast<uint32_t>(m_currentStep * 1664525u + m_activeVoices.size() * 1013904223u + 12345u);
			newVoice.drumKit = m_rack.drumKit;

			// Role-specific envelopes, stereo unison, filter modulation, and FX sends
			switch (instrument)
			{
				case 0: // Lead: singing/pluck envelope + warm chorus unison + reverb & ping-pong delay
				{
					newVoice.attack = 0.008f;
					newVoice.hold = clampedDur * 0.42f;
					newVoice.decay = (std::max)(0.08f, clampedDur * 0.45f);
					newVoice.sustainLevel = 0.52f;
					newVoice.release = (std::max)(0.10f, clampedDur * 0.45f);
					newVoice.detuneRatio = 1.0032f; // ~5.5 cents warm analog chorus
					newVoice.unisonMix = 0.65f;
					newVoice.stereoSpread = 0.36f;
					newVoice.filterEnvAmount = 0.75f;
					newVoice.filterEnvAttack = 0.0f;
					newVoice.filterEnvDecay = (std::max)(0.045f, clampedDur * 0.35f);
					newVoice.reverbSend = 0.34f;
					newVoice.delaySend = 0.26f;
					newVoice.sidechainDepth = 0.08f;
					break;
				}
				case 1: // Bass: punchy mono attack, solid sustain, snappy resonant filter pluck, dry low end
				{
					newVoice.attack = 0.005f;
					newVoice.hold = clampedDur * 0.50f;
					newVoice.decay = (std::max)(0.08f, clampedDur * 0.35f);
					newVoice.sustainLevel = 0.62f;
					newVoice.release = (std::max)(0.08f, (std::min)(0.26f, clampedDur * 0.38f));
					newVoice.detuneRatio = 1.0f;
					newVoice.unisonMix = 0.0f;
					newVoice.stereoSpread = 0.0f;
					newVoice.filterEnvAmount = 1.15f; // Warm punchy pluck transient
					newVoice.filterEnvAttack = 0.0f;
					newVoice.filterEnvDecay = 0.075f;
					newVoice.reverbSend = 0.0f;
					newVoice.delaySend = 0.0f;
					newVoice.sidechainDepth = 0.16f;
					break;
				}
				case 4: // Pad / EP: lush slow swell, sustained body, wide detuned chorus, rich reverb
				{
					newVoice.attack = std::clamp(clampedDur * 0.14f, 0.045f, 0.24f);
					newVoice.hold = clampedDur * 0.62f;
					newVoice.decay = (std::max)(0.25f, clampedDur * 0.55f);
					newVoice.sustainLevel = 0.72f;
					newVoice.release = (std::max)(0.28f, clampedDur * 0.50f);
					newVoice.detuneRatio = 1.0046f; // ~8 cents lush Juno/Prophet stereo width
					newVoice.unisonMix = 0.85f;
					newVoice.stereoSpread = 0.58f;
					newVoice.filterEnvAmount = 0.55f;
					newVoice.filterEnvAttack = newVoice.attack * 1.4f;
					newVoice.filterEnvDecay = (std::max)(0.35f, clampedDur * 0.75f);
					newVoice.reverbSend = 0.52f;
					newVoice.delaySend = 0.10f;
					newVoice.sidechainDepth = 0.26f;
					break;
				}
				case 5: // Kick: tight instantaneous punch, completely dry
				{
					newVoice.attack = 0.0005f;
					newVoice.hold = 0.0f;
					newVoice.decay = clampedDur;
					newVoice.sustainLevel = 0.0f;
					newVoice.release = clampedDur;
					break;
				}
				case 6: // Snare: snappy transient with crisp studio room reverb
				{
					newVoice.attack = 0.0005f;
					newVoice.hold = 0.0f;
					newVoice.decay = clampedDur;
					newVoice.sustainLevel = 0.0f;
					newVoice.release = clampedDur;
					newVoice.reverbSend = 0.24f;
					break;
				}
				case 7: // Hi-Hat: crisp metallic tick with subtle room air
				{
					newVoice.attack = 0.0005f;
					newVoice.hold = 0.0f;
					newVoice.decay = clampedDur;
					newVoice.sustainLevel = 0.0f;
					newVoice.release = clampedDur;
					newVoice.reverbSend = 0.14f;
					break;
				}
				case 8: // UI Positive Click (dry, instant)
				{
					newVoice.attack = 0.0003f;
					newVoice.hold = 0.0f;
					newVoice.decay = clampedDur;
					newVoice.sustainLevel = 0.0f;
					newVoice.release = clampedDur;
					break;
				}
				case 9: // UI Negative Error (dry, instant)
				{
					newVoice.attack = 0.0006f;
					newVoice.hold = 0.0f;
					newVoice.decay = clampedDur;
					newVoice.sustainLevel = 0.0f;
					newVoice.release = clampedDur;
					break;
				}
				default:
				{
					newVoice.attack = 0.006f;
					newVoice.hold = 0.0f;
					newVoice.decay = clampedDur;
					newVoice.sustainLevel = 0.0f;
					newVoice.release = clampedDur;
					break;
				}
			}

			// Assign waveform & per-voice parameter based on channel role
			auto setMelodicWave = [&](WaveType w)
			{
				newVoice.waveType = w;
				if (w == WaveType::FMPluck)
					newVoice.waveParam = m_rack.fmModIndex;
				else if (w == WaveType::PulseSquare)
					newVoice.waveParam = std::clamp(m_rack.pulseWidth, 0.05f, 0.50f);
				else if (w == WaveType::Wavefolder)
					newVoice.waveParam = m_rack.foldDrive;
				else
					newVoice.waveParam = 0.0f;
			};
			if (instrument == 0) // Lead
				setMelodicWave(m_rack.lead);
			else if (instrument == 1) // Bass
				setMelodicWave(m_rack.bass);
			else if (instrument == 4) // Pad
				setMelodicWave(m_rack.pad);
			else
			{
				newVoice.waveType = WaveType::SoftSine;
				newVoice.waveParam = 0.0f;
			}

			return newVoice;
		}

		void SdfMusicEngine::playNote(float freq, float amp, float durationSec, int instrument, float pan,
									  float filterCutoff, float filterQ)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			MusicVoice newVoice = buildVoice(freq, amp, durationSec, instrument, pan, filterCutoff, filterQ);
			addVoice(newVoice);
		}

		void SdfMusicEngine::render(float* buffer, uint32_t frameCount, uint32_t channels)
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			if (!m_playing || frameCount == 0 || channels != 2)
				return;

			const float sampleRateF = static_cast<float>(m_sampleRate);
			const float invSampleRate = 1.0f / sampleRateF;

			// Process in cache-friendly zero-allocation fixed sub-blocks so voices and stereo FX buses stay lock-free
			constexpr uint32_t FX_BLOCK = 256;
			float revSendL[FX_BLOCK];
			float revSendR[FX_BLOCK];
			float delSendL[FX_BLOCK];
			float delSendR[FX_BLOCK];
			float sidechainCurve[FX_BLOCK];

			// Sidechain decay (~165 ms time constant)
			const float sidechainDecayCoeff = expf(-invSampleRate / 0.165f);

			// Stereo delay feedback filter coefficients (~2700 Hz LP, ~200 Hz HP)
			const float delLpCoeff = 1.0f - expf(-2.0f * static_cast<float>(M_PI) * 2700.0f * invSampleRate);
			const float delHpCoeff = expf(-2.0f * static_cast<float>(M_PI) * 200.0f * invSampleRate);
			const float revHpCoeff = expf(-2.0f * static_cast<float>(M_PI) * 160.0f * invSampleRate);

			uint32_t frameOffset = 0;
			while (frameOffset < frameCount)
			{
				const uint32_t chunkFrames = (std::min)(FX_BLOCK, frameCount - frameOffset);
				float* chunkOut = buffer + static_cast<size_t>(frameOffset) * 2;

				std::fill_n(revSendL, chunkFrames, 0.0f);
				std::fill_n(revSendR, chunkFrames, 0.0f);
				std::fill_n(delSendL, chunkFrames, 0.0f);
				std::fill_n(delSendR, chunkFrames, 0.0f);

				// Advance kick sidechain envelope across this sub-block
				for (uint32_t i = 0; i < chunkFrames; ++i)
				{
					sidechainCurve[i] = m_sidechainEnv;
					m_sidechainEnv = flushDenormal(m_sidechainEnv * sidechainDecayCoeff);
				}

				const float chunkDur = static_cast<float>(chunkFrames) * invSampleRate;

				for (auto& voice : m_activeVoices)
				{
					if (voice.finished)
						continue;

					// Sample-accurate start delay (for chord strumming, swing, and micro-humanization)
					uint32_t startIdx = 0;
					if (voice.startDelay > 0.0f)
					{
						if (voice.startDelay >= chunkDur)
						{
							voice.startDelay -= chunkDur;
							continue;
						}
						startIdx = static_cast<uint32_t>(voice.startDelay * sampleRateF);
						if (startIdx >= chunkFrames)
						{
							voice.startDelay -= chunkDur;
							continue;
						}
						voice.startDelay = 0.0f;
					}

					const float effCutoff = (voice.instrument == 8 || voice.instrument == 9)
												? voice.filterCutoff
												: (std::min)(voice.filterCutoff, m_concussionFilterCutoff);
					const float qVal = (voice.filterQ > 0.01f) ? voice.filterQ : 0.7071f;

					// Baseline 2-pole TPT SVF coefficients
					const float clampedCutoff = std::clamp(effCutoff, 20.0f, sampleRateF * 0.45f);
					const float gBase = std::tan(static_cast<float>(M_PI) * clampedCutoff * invSampleRate);
					const float kBase = 1.0f / qVal;
					const float a1Base = 1.0f / (1.0f + gBase * (gBase + kBase));
					const float a2Base = gBase * a1Base;

					const bool hasFilterEnv = (voice.filterEnvAmount > 0.001f);
					const bool hasUnison = (voice.unisonMix > 0.001f && voice.detuneRatio != 1.0f &&
											(voice.instrument == 0 || voice.instrument == 4));
					const float fadeStep = voice.fadeRate * invSampleRate;
					const float stereoW = 0.5f * std::clamp(voice.stereoSpread, 0.0f, 0.90f);
					const float unisonWeight = std::clamp(voice.unisonMix, 0.0f, 1.0f);

					for (uint32_t i = startIdx; i < chunkFrames; ++i)
					{
						// Forced fade-out (ducking / mono legato steal)
						if (voice.fadeRate > 0.0f)
						{
							voice.fadeGain -= fadeStep;
							if (voice.fadeGain <= 0.0f)
							{
								voice.fadeGain = 0.0f;
								voice.finished = true;
								break;
							}
						}

						float env = voice.amplitude * computeVoiceEnvelope(voice, voice.time) * voice.fadeGain;

						// Apply gentle kick-triggered sidechain breathing to pads/bass
						if (voice.sidechainDepth > 0.0f && sidechainCurve[i] > 0.001f)
						{
							env *= (1.0f - voice.sidechainDepth * sidechainCurve[i]);
						}

						// Legato portamento pitch glide
						float currentFreq = voice.frequency;
						if (voice.glideTime > 0.0f && voice.time < voice.glideTime * 3.5f)
						{
							float glideFrac = expf(-voice.time / (std::max)(0.005f, voice.glideTime * 0.40f));
							currentFreq = voice.frequency + (voice.startFrequency - voice.frequency) * glideFrac;
						}

						// Subtle expressive delayed vibrato on held lead notes
						if (voice.instrument == 0 && voice.time > 0.16f)
						{
							float vibOnset = std::clamp((voice.time - 0.16f) / 0.24f, 0.0f, 1.0f);
							float vibRate = 5.3f;
							float vibDepth = 0.0042f;
							float vib =
								vibDepth * vibOnset * sinf(voice.time * 2.0f * static_cast<float>(M_PI) * vibRate);
							currentFreq *= (1.0f + vib);
						}

						const float phaseInc = currentFreq * invSampleRate;
						const float p = voice.phase * 2.0f * static_cast<float>(M_PI);

						float rawSample = 0.0f;
						float rawSample2 = 0.0f;

						switch (voice.instrument)
						{
							case 5: // Kick Drum (Variant influenced by drumKit)
							{
								if (voice.drumKit == 1) // Punchy acoustic kick
								{
									float pitchDrop = 145.0f * expf(-voice.time / 0.030f);
									currentFreq = (voice.frequency > 15.0f ? voice.frequency : 55.0f) + pitchDrop;
									float s = sinf(p);
									rawSample = 1.15f * s - 0.15f * s * s * s;
									if (voice.time < 0.003f)
									{
										rawSample += 0.28f * fastNoise(voice.rngState);
									}
								}
								else if (voice.drumKit == 2) // Industrial / Overdriven 909 kick
								{
									float pitchDrop = 120.0f * expf(-voice.time / 0.024f);
									currentFreq = (voice.frequency > 15.0f ? voice.frequency : 44.0f) + pitchDrop;
									float s = sinf(p);
									rawSample = std::clamp(1.6f * s - 0.6f * s * s * s, -1.0f, 1.0f);
									if (voice.time < 0.006f)
									{
										rawSample += 0.40f * fastNoise(voice.rngState);
									}
								}
								else // Kit 0: Deep 808 kick
								{
									float pitchDrop = 100.0f * expf(-voice.time / 0.026f);
									currentFreq = (voice.frequency > 15.0f ? voice.frequency : 48.0f) + pitchDrop;
									float s = sinf(p);
									rawSample = 1.25f * s - 0.25f * s * s * s;
									if (voice.time < 0.004f)
									{
										rawSample += 0.32f * fastNoise(voice.rngState);
									}
								}
								if (m_ducking > 0.05f)
								{
									float drive = 1.0f + 0.40f * m_ducking;
									rawSample = std::clamp(
										rawSample * drive - 0.05f * rawSample * rawSample * rawSample, -0.95f, 0.95f);
								}
								break;
							}
							case 6: // Snare Drum (Full pitched body + 1-pole high-passed crisp snare wires)
							{
								float basePitch = (voice.frequency > 20.0f) ? voice.frequency : 170.0f;
								float noise = fastNoise(voice.rngState);
								// Reuse phase2 as 1-pole LP tracker to extract crisp high-passed snare rattle (>1.5
								// kHz)
								voice.phase2 = flushDenormal(voice.phase2 + 0.22f * (noise - voice.phase2));
								float crispNoise = noise - voice.phase2;
								float bodyEnv = expf(-voice.time / 0.055f);

								if (voice.drumKit == 1) // Resonant wood/acoustic snare
								{
									currentFreq = basePitch + 65.0f * expf(-voice.time / 0.016f);
									float bodyTone = sinf(p) * bodyEnv;
									rawSample = 0.62f * bodyTone + 0.58f * crispNoise;
								}
								else if (voice.drumKit == 2) // Industrial metallic ring snare
								{
									currentFreq = (basePitch * 0.85f) + 85.0f * expf(-voice.time / 0.022f);
									float bodyTone = sinf(p) * bodyEnv;
									float ring = sinf(p * 2.73f) * expf(-voice.time / 0.08f);
									rawSample = 0.34f * bodyTone + 0.26f * ring + 0.62f * crispNoise;
								}
								else // Kit 0: Crisp modern snappy snare
								{
									currentFreq = basePitch + 72.0f * expf(-voice.time / 0.018f);
									float bodyTone = sinf(p) * bodyEnv;
									rawSample = 0.48f * bodyTone + 0.68f * crispNoise;
								}
								break;
							}
							case 7: // Hi-Hat (1-pole high-pass removes low mud, SVF shapes top-end sparkle)
							{
								float noise = fastNoise(voice.rngState);
								float metallic = 0.0f;
								if (voice.drumKit == 1)
								{
									metallic = sinf(p * 1.61f) + 0.5f * sinf(p * 2.43f);
									rawSample = 0.72f * noise + 0.22f * metallic;
								}
								else if (voice.drumKit == 2)
								{
									metallic = sinf(p * 1.41f) * sinf(p * 3.14f);
									rawSample = 0.52f * noise + 0.48f * metallic;
								}
								else
								{
									metallic = sinf(p * 1.37f) * sinf(p * 2.81f) + 0.35f * sinf(p * 4.19f);
									rawSample = 0.65f * noise + 0.30f * metallic;
								}
								// High-pass around ~5.5 kHz using phase2 state so hats sit airy & mud-free
								voice.phase2 = flushDenormal(voice.phase2 + 0.56f * (rawSample - voice.phase2));
								rawSample = (rawSample - voice.phase2) * 1.45f;
								break;
							}
							case 1: // Bass (PolyBLEP / warm analog + mono low-end punch)
							{
								rawSample = evaluateOscillator(voice.waveType, voice.phase, phaseInc, voice.waveParam,
															   voice.time, voice.decay, 1);
								// Subtle soft warmth on bass
								rawSample = std::tanh(rawSample * 1.12f) * 0.92f;
								if (m_ducking > 0.05f)
								{
									float drive = 1.0f + 1.5f * m_ducking;
									float x = rawSample * drive;
									rawSample = std::clamp(x - 0.14f * x * x * x, -0.85f, 0.85f);
								}
								break;
							}
							case 2: // Square (Direct effect / death)
								rawSample = (voice.phase < 0.5f) ? 0.55f : -0.55f;
								break;
							case 4: // Chord Pad / Warm EP (Dual-oscillator stereo unison!)
							{
								rawSample = evaluateOscillator(voice.waveType, voice.phase, phaseInc, voice.waveParam,
															   voice.time, voice.decay, 4);
								if (hasUnison)
								{
									const float dt2 = phaseInc * voice.detuneRatio;
									rawSample2 = evaluateOscillator(voice.waveType, voice.phase2, dt2, voice.waveParam,
																	voice.time, voice.decay, 4);
								}
								break;
							}
							case 3: // Noise
								rawSample = fastNoise(voice.rngState);
								break;
							case 8: // UI Positive Click (Crisp tactile mechanical click & resonant pop)
							{
								float baseFreq = voice.frequency;
								while (baseFreq > 880.0f)
									baseFreq *= 0.5f;
								while (baseFreq < 440.0f)
									baseFreq *= 2.0f;

								float pitchSnap = 1800.0f * expf(-voice.time / 0.0022f);
								currentFreq = baseFreq + pitchSnap;

								float snap1 = expf(-voice.time / 0.0016f) *
											  (0.35f * fastNoise(voice.rngState) + 0.65f * sinf(p * 2.5f));

								float t2 = voice.time - 0.0022f;
								float snap2 = (t2 > 0.0f) ? expf(-t2 / 0.0012f) * (0.40f * fastNoise(voice.rngState) +
																				   0.60f * cosf(p * 3.5f))
														  : 0.0f;

								float body = sinf(p) + 0.28f * sinf(p * 2.0f) + 0.10f * sinf(p * 3.0f);
								float raw = 1.35f * snap1 + 1.10f * snap2 + 0.95f * body;
								rawSample = std::tanh(raw * 1.25f) * 0.90f;
								break;
							}
							case 9: // UI Negative Error (Clear invalid input rejection)
							{
								float dropFactor = (std::max)(0.5f, 1.0f - 0.22f * (voice.time / voice.release));
								currentFreq = voice.frequency * dropFactor;

								float s = sinf(p);
								float saw =
									s - 0.45f * sinf(p * 2.0f) + 0.30f * sinf(p * 3.0f) - 0.18f * sinf(p * 4.0f);
								float pulse = (s > 0.04f ? 0.70f : -0.70f);
								float roughTone = 0.50f * saw + 0.50f * pulse;

								float noise = fastNoise(voice.rngState);
								float grit = 0.25f * noise * fabsf(s);
								rawSample = std::clamp((roughTone + grit) * 1.30f, -0.92f, 0.92f);
								break;
							}
							case 0: // Lead Melody (Rich PolyBLEP + stereo unison + warm subtle tube drive)
							default:
							{
								float s1 = evaluateOscillator(voice.waveType, voice.phase, phaseInc, voice.waveParam,
															  voice.time, voice.decay, 0);
								float driven1 = s1 * 1.12f + 0.05f * s1 * std::abs(s1);
								rawSample = std::tanh(driven1) * 0.90f;
								if (hasUnison)
								{
									const float dt2 = phaseInc * voice.detuneRatio;
									float s2 = evaluateOscillator(voice.waveType, voice.phase2, dt2, voice.waveParam,
																  voice.time, voice.decay, 0);
									float driven2 = s2 * 1.12f + 0.05f * s2 * std::abs(s2);
									rawSample2 = std::tanh(driven2) * 0.90f;
								}
								break;
							}
						}

						// Dynamic per-voice filter envelope (lead pluck, bass punch, pad slow swell)
						float gLocal = gBase;
						float kLocal = kBase;
						float a1Local = a1Base;
						float a2Local = a2Base;
						if (hasFilterEnv)
						{
							float fEnv = 0.0f;
							if (voice.filterEnvAttack > 0.001f && voice.time < voice.filterEnvAttack)
							{
								fEnv = voice.time / voice.filterEnvAttack;
							}
							else
							{
								float ft = (std::max)(0.0f, voice.time - voice.filterEnvAttack);
								fEnv = expf(-ft / (std::max)(0.02f, voice.filterEnvDecay));
							}

							float baseRatio = (voice.instrument == 4) ? 0.65f : 0.72f;
							float dynCutoff = std::clamp(effCutoff * (baseRatio + voice.filterEnvAmount * fEnv), 25.0f,
														 sampleRateF * 0.45f);
							float dynQ = qVal + ((voice.instrument == 0) ? 0.60f * fEnv : 0.25f * fEnv);
							gLocal = std::tan(static_cast<float>(M_PI) * dynCutoff * invSampleRate);
							kLocal = 1.0f / dynQ;
							a1Local = 1.0f / (1.0f + gLocal * (gLocal + kLocal));
							a2Local = gLocal * a1Local;
						}

						// 2-pole TPT SVF on primary oscillator (and parallel SVF on unison oscillator for true stereo!)
						auto runSvf = [&](float input, float& s1, float& s2) -> float
						{
							float v1 = a1Local * s1 + a2Local * (input - s2);
							float v2 = s2 + gLocal * v1;
							s1 = flushDenormal(2.0f * v1 - s1);
							s2 = flushDenormal(2.0f * v2 - s2);
							if (voice.filterMode == FilterMode::BandPass)
							{
								return v1;
							}
							if (voice.filterMode == FilterMode::HighPass)
							{
								return input - kLocal * v1 - v2;
							}
							return v2;
						};

						float filtered1 = runSvf(rawSample, voice.filterS1, voice.filterS2);
						float filtered2 = hasUnison ? runSvf(rawSample2, voice.filterS1R, voice.filterS2R) : filtered1;

						float sample1 = env * filtered1;
						float sample2 = hasUnison ? (env * filtered2) : sample1;

						if (m_ducking > 0.05f && voice.instrument != 8 && voice.instrument != 9)
						{
							float roughDrive = 1.0f + 0.45f * m_ducking;
							float invSqrtDrive = 1.0f / std::sqrt(roughDrive);
							sample1 = std::tanh(sample1 * roughDrive) * invSqrtDrive;
							if (hasUnison)
							{
								sample2 = std::tanh(sample2 * roughDrive) * invSqrtDrive;
							}
						}

						if (m_isDead && m_deathStage >= 4)
						{
							float fade = expf(-m_deathSilenceTimer / 1.5f);
							sample1 *= fade;
							sample2 *= fade;
						}

						// Advance primary (and unison) phase accumulators
						const float actualPhaseInc = currentFreq * invSampleRate;
						voice.phase += actualPhaseInc;
						if (voice.phase >= 1.0f)
						{
							voice.phase -= std::floor(voice.phase);
						}
						if (hasUnison)
						{
							voice.phase2 += actualPhaseInc * voice.detuneRatio;
							if (voice.phase2 >= 1.0f)
							{
								voice.phase2 -= std::floor(voice.phase2);
							}
						}
						voice.time += invSampleRate;

						// True filtered stereo unison spread (unity-gain normalized, zero unfiltered buzz)
						float outL = sample1 * voice.leftGain;
						float outR = sample1 * voice.rightGain;
						if (hasUnison)
						{
							float s2Blended = sample1 + unisonWeight * (sample2 - sample1);
							float mixL = (0.5f + stereoW) * sample1 + (0.5f - stereoW) * s2Blended;
							float mixR = (0.5f - stereoW) * sample1 + (0.5f + stereoW) * s2Blended;
							outL = mixL * voice.leftGain;
							outR = mixR * voice.rightGain;
						}

						chunkOut[i * 2 + 0] += outL;
						chunkOut[i * 2 + 1] += outR;

						if (voice.reverbSend > 0.001f)
						{
							revSendL[i] += outL * voice.reverbSend;
							revSendR[i] += outR * voice.reverbSend;
						}
						if (voice.delaySend > 0.001f)
						{
							delSendL[i] += outL * voice.delaySend;
							delSendR[i] += outR * voice.delaySend;
						}
					}

					const float totalHoldEnd = voice.attack + voice.hold;
					if (voice.time > totalHoldEnd &&
						(voice.amplitude * computeVoiceEnvelope(voice, voice.time) * voice.fadeGain < 0.0004f ||
						 (m_isDead && m_deathStage >= 4 && m_deathSilenceTimer > 5.0f)))
					{
						voice.finished = true;
					}
				}

				// -------------------------------------------------------------
				// MASTER STEREO FX BUS: Tempo-Synced Ping-Pong Delay + Modulated 4-Line Hadamard FDN Reverb
				// -------------------------------------------------------------
				const float fxGain = (m_volume > 0.001f) ? 1.0f : 0.0f;
				const float deathFxFade = (m_isDead && m_deathStage >= 4) ? expf(-m_deathSilenceTimer / 1.8f) : 1.0f;
				const float wetMaster = fxGain * deathFxFade;

				// 1. Stereo Ping-Pong Delay
				const size_t delBufSize = m_delayBus.bufL.size();
				if (delBufSize > 8 && wetMaster > 0.0f)
				{
					const float maxRead = static_cast<float>(delBufSize - 4);
					constexpr float delFeedback = 0.36f;

					for (uint32_t i = 0; i < chunkFrames; ++i)
					{
						m_delayBus.currentDelaySamples +=
							(m_delayBus.targetDelaySamples - m_delayBus.currentDelaySamples) * 0.0004f;
						float delaySamps = std::clamp(m_delayBus.currentDelaySamples, 64.0f, maxRead);

						float readPos = static_cast<float>(m_delayBus.writeIdx) - delaySamps;
						if (readPos < 0.0f)
						{
							readPos += static_cast<float>(delBufSize);
						}
						size_t idx0 = static_cast<size_t>(readPos) % delBufSize;
						size_t idx1 = (idx0 + 1) % delBufSize;
						float frac = readPos - std::floor(readPos);

						float dL = m_delayBus.bufL[idx0] + frac * (m_delayBus.bufL[idx1] - m_delayBus.bufL[idx0]);
						float dR = m_delayBus.bufR[idx0] + frac * (m_delayBus.bufR[idx1] - m_delayBus.bufR[idx0]);

						// Warm band-limited feedback path (2.7 kHz LP + 200 Hz HP)
						m_delayBus.lpL = flushDenormal(m_delayBus.lpL + delLpCoeff * (dL - m_delayBus.lpL));
						m_delayBus.lpR = flushDenormal(m_delayBus.lpR + delLpCoeff * (dR - m_delayBus.lpR));

						float hpOutL =
							flushDenormal(delHpCoeff * (m_delayBus.hpL + m_delayBus.lpL - m_delayBus.prevInL));
						float hpOutR =
							flushDenormal(delHpCoeff * (m_delayBus.hpR + m_delayBus.lpR - m_delayBus.prevInR));
						m_delayBus.prevInL = m_delayBus.lpL;
						m_delayBus.prevInR = m_delayBus.lpR;
						m_delayBus.hpL = hpOutL;
						m_delayBus.hpR = hpOutR;

						// Ping-pong cross-feedback (biased slightly to L on entry so centered leads bounce L -> R -> L)
						float pingInL = delSendL[i] * 0.85f + delSendR[i] * 0.25f;
						float pingInR = delSendR[i] * 0.45f;
						m_delayBus.bufL[m_delayBus.writeIdx] = std::clamp(pingInL + hpOutR * delFeedback, -3.0f, 3.0f);
						m_delayBus.bufR[m_delayBus.writeIdx] = std::clamp(pingInR + hpOutL * delFeedback, -3.0f, 3.0f);
						m_delayBus.writeIdx = (m_delayBus.writeIdx + 1) % delBufSize;

						float wetL = hpOutL * 0.50f * wetMaster;
						float wetR = hpOutR * 0.50f * wetMaster;
						chunkOut[i * 2 + 0] += wetL;
						chunkOut[i * 2 + 1] += wetR;

						// Feed a touch of delay echoes into the reverb hall so echoes sit in the same space
						revSendL[i] += wetL * 0.28f;
						revSendR[i] += wetR * 0.28f;
					}
				}

				// 2. Modulated 4-Line Hadamard FDN Stereo Reverb
				if (!m_reverbBus.lines[0].empty() && wetMaster > 0.0f)
				{
					constexpr float diffG = 0.50f;
					constexpr float revFeedback = 0.77f; // ~1.3s studio hall RT60 (lush, never muddy)
					constexpr float revDamp = 0.36f;	 // Warm high-frequency absorption
					const float modInc = 0.45f * invSampleRate;

					for (uint32_t i = 0; i < chunkFrames; ++i)
					{
						float xL = revSendL[i];
						float xR = revSendR[i];

						// 2 cascaded Schroeder allpass diffusers per channel for silky transient smearing
						for (size_t d = 0; d < StereoReverbBus::NUM_DIFFUSERS; ++d)
						{
							auto& bL = m_reverbBus.diffL[d];
							auto& bR = m_reverbBus.diffR[d];
							size_t iL = m_reverbBus.diffIdx[d] % bL.size();
							size_t iR = m_reverbBus.diffIdx[d] % bR.size();

							float delL = bL[iL];
							float vL = xL + diffG * delL;
							bL[iL] = flushDenormal(vL);
							xL = delL - diffG * vL;

							float delR = bR[iR];
							float vR = xR + diffG * delR;
							bR[iR] = flushDenormal(vR);
							xR = delR - diffG * vR;

							m_reverbBus.diffIdx[d]++;
						}

						// Slow LFO modulation on lines 0 & 2 eliminates metallic comb resonances
						m_reverbBus.modPhase += modInc;
						if (m_reverbBus.modPhase >= 1.0f)
						{
							m_reverbBus.modPhase -= 1.0f;
						}
						float lfo = sinf(m_reverbBus.modPhase * 2.0f * static_cast<float>(M_PI)) * 3.2f;

						float tap[StereoReverbBus::NUM_LINES];
						for (size_t k = 0; k < StereoReverbBus::NUM_LINES; ++k)
						{
							const auto& line = m_reverbBus.lines[k];
							const size_t len = line.size();
							if (k == 0 || k == 2)
							{
								float offset = (k == 0) ? (4.0f + lfo) : (4.0f - lfo);
								float rPos = static_cast<float>(m_reverbBus.writeIdx[k]) + offset;
								while (rPos >= static_cast<float>(len))
									rPos -= static_cast<float>(len);
								size_t r0 = static_cast<size_t>(rPos) % len;
								size_t r1 = (r0 + 1) % len;
								float f = rPos - std::floor(rPos);
								tap[k] = line[r0] + f * (line[r1] - line[r0]);
							}
							else
							{
								tap[k] = line[m_reverbBus.writeIdx[k]];
							}
							// Per-line high-frequency damping
							m_reverbBus.dampState[k] = flushDenormal(
								m_reverbBus.dampState[k] + (1.0f - revDamp) * (tap[k] - m_reverbBus.dampState[k]));
						}

						const float s0 = m_reverbBus.dampState[0];
						const float s1 = m_reverbBus.dampState[1];
						const float s2 = m_reverbBus.dampState[2];
						const float s3 = m_reverbBus.dampState[3];

						// Orthogonal Hadamard mixing matrix (spectral norm = 1.0)
						const float h0 = 0.5f * (s0 + s1 + s2 + s3);
						const float h1 = 0.5f * (s0 - s1 + s2 - s3);
						const float h2 = 0.5f * (s0 + s1 - s2 - s3);
						const float h3 = 0.5f * (s0 - s1 - s2 + s3);

						const float in0 = xL * 0.50f + h0 * revFeedback;
						const float in1 = xR * 0.50f + h1 * revFeedback;
						const float in2 = xL * 0.50f + h2 * revFeedback;
						const float in3 = xR * 0.50f + h3 * revFeedback;

						const float inputs[4] = {in0, in1, in2, in3};
						for (size_t k = 0; k < StereoReverbBus::NUM_LINES; ++k)
						{
							auto& line = m_reverbBus.lines[k];
							line[m_reverbBus.writeIdx[k]] = std::clamp(inputs[k], -3.0f, 3.0f);
							m_reverbBus.writeIdx[k] = (m_reverbBus.writeIdx[k] + 1) % line.size();
						}

						// Wide decorrelated stereo tap + 160 Hz high-pass to keep low end clean
						float rawRevL = 0.34f * (s0 + s2 - 0.30f * s1);
						float rawRevR = 0.34f * (s1 + s3 - 0.30f * s0);

						float revOutL =
							flushDenormal(revHpCoeff * (m_reverbBus.outHpStateL + rawRevL - m_reverbBus.outHpPrevL));
						float revOutR =
							flushDenormal(revHpCoeff * (m_reverbBus.outHpStateR + rawRevR - m_reverbBus.outHpPrevR));
						m_reverbBus.outHpPrevL = rawRevL;
						m_reverbBus.outHpPrevR = rawRevR;
						m_reverbBus.outHpStateL = revOutL;
						m_reverbBus.outHpStateR = revOutR;

						chunkOut[i * 2 + 0] += revOutL * wetMaster;
						chunkOut[i * 2 + 1] += revOutR * wetMaster;
					}
				}

				frameOffset += chunkFrames;
			}

			m_activeVoices.erase(std::remove_if(m_activeVoices.begin(), m_activeVoices.end(),
												[](const MusicVoice& v) { return v.finished; }),
								 m_activeVoices.end());
		}

		const char* SdfMusicEngine::getWaveTypeName(WaveType waveType)
		{
			switch (waveType)
			{
				case WaveType::SoftSine:
					return "Soft Sine (Warm)";
				case WaveType::BandlimitedSaw:
					return "Bandlimited Saw (Bright)";
				case WaveType::PulseSquare:
					return "Pulse Square (Reedy)";
				case WaveType::FMPluck:
					return "FM Pluck (Bell/Metallic)";
				case WaveType::Wavefolder:
					return "Wavefolder (Buchla/Evolving)";
				default:
					return "Unknown";
			}
		}

		const char* SdfMusicEngine::getDrumKitName(int kit)
		{
			switch (kit)
			{
				case 1:
					return "Acoustic Punch";
				case 2:
					return "Industrial / 909";
				case 0:
				default:
					return "Deep 808 Electronic";
			}
		}

		const char* SdfMusicEngine::getLeadStyleName(LeadStyle style)
		{
			switch (style)
			{
				case LeadStyle::Auto:
					return "Auto (From Shape)";
				case LeadStyle::RepeatingHook:
					return "Repeating Hook (Call & Response)";
				case LeadStyle::ChordArpeggio:
					return "Chord Arpeggio (Synthwave)";
				case LeadStyle::LyricalSinging:
					return "Lyrical Singing (Slow/Ambient)";
				default:
					return "Unknown";
			}
		}

		LeadStyle SdfMusicEngine::getEffectiveLeadStyle() const
		{
			std::lock_guard<std::recursive_mutex> lock(m_songMutex);
			if (m_leadStyle != LeadStyle::Auto)
			{
				return m_leadStyle;
			}
			if (m_motionNorm < 0.22f && m_shapeParams.melodyDensity < 0.45f)
			{
				return LeadStyle::LyricalSinging;
			}
			if (m_currentSong &&
				((m_currentSong->getFingerprint().structuralHash % 3u) == 1u || m_shapeParams.syncopation > 0.55f))
			{
				return LeadStyle::ChordArpeggio;
			}
			return LeadStyle::RepeatingHook;
		}

		float SdfMusicEngine::getTempo() const
		{
			if (!m_currentSong)
				return 120.0f;

			float baseTempo = m_currentSong->getTempo() * m_shapeParams.tempoFactor * m_tempoFromMotion;
			float surgeTempoMult = 1.0f + 0.18f * m_surgeLevel;
			float duckTempoMult = 1.0f - 0.16f * m_ducking;
			float dynamicTempo = baseTempo * surgeTempoMult * duckTempoMult;
			return (std::max)(5.0f, dynamicTempo);
		}

		float SdfMusicEngine::getTimeBetweenBeats() const
		{
			return 60.0f / getTempo();
		}

	} // namespace WeirdAudio
} // namespace WeirdEngine

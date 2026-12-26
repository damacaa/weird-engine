#include "cluster-editor/ClusterEditor.h"

namespace WeirdEngine::Tools
{
	bool ClusterEditor::collectBallPositionsAndCentroid(std::vector<vec2>& outPositions, vec2& outCenter) const
	{
		outPositions.clear();
		outCenter = vec2(0.0f);
		if (m_tempRegistry == nullptr || m_balls.empty())
		{
			return false;
		}

		outPositions.resize(m_balls.size(), vec2(0.0f));
		size_t count = 0;
		for (size_t i = 0; i < m_balls.size(); ++i)
		{
			const Entity ent = m_balls[i].entity;
			if (!hasTransform(ent))
			{
				continue;
			}
			const auto& t = m_tempRegistry->getComponent<Transform>(ent);
			outPositions[i] = vec2(t.position.x, t.position.y);
			outCenter += outPositions[i];
			++count;
		}
		if (count == 0)
		{
			outPositions.clear();
			return false;
		}
		outCenter /= static_cast<float>(count);
		return true;
	}

	void ClusterEditor::writeBallPositionsToECS(const std::vector<vec2>& positions)
	{
		if (m_tempRegistry == nullptr)
		{
			return;
		}
		const size_t count = (std::min)(m_balls.size(), positions.size());
		for (size_t i = 0; i < count; ++i)
		{
			const Entity ent = m_balls[i].entity;
			if (hasTransform(ent))
			{
				auto& t = m_tempRegistry->getComponent<Transform>(ent);
				t.position.x = positions[i].x;
				t.position.y = positions[i].y;
				m_tempRegistry->setComponentDirty(t);
			}
			if (m_tempRegistry->hasComponent<RigidBody2D>(ent))
			{
				auto& rb = m_tempRegistry->getComponent<RigidBody2D>(ent);
				rb.velocity = vec2(0.0f);
				m_tempRegistry->setComponentDirty(rb);
			}
		}
	}

	void ClusterEditor::applyRotationFromPositions(const std::vector<vec2>& sourcePositions, vec2 center,
												   float angleDeg)
	{
		if (sourcePositions.size() != m_balls.size())
		{
			return;
		}
		const float rad = glm::radians(angleDeg);
		const float cosA = std::cos(rad);
		const float sinA = std::sin(rad);

		std::vector<vec2> rotated(sourcePositions.size());
		for (size_t i = 0; i < sourcePositions.size(); ++i)
		{
			const vec2 rel = sourcePositions[i] - center;
			rotated[i] = center + vec2(rel.x * cosA - rel.y * sinA, rel.x * sinA + rel.y * cosA);
		}
		writeBallPositionsToECS(rotated);
		if (m_tempRegistry)
		{
			ShapeBindingSystem::update(*m_tempRegistry);
		}
	}

	void ClusterEditor::rotateClusterByDegrees(float angleDeg)
	{
		if (m_balls.size() < 2 || std::abs(angleDeg) < 1e-6f)
		{
			return;
		}

		std::vector<vec2> sourcePositions;
		vec2 center(0.0f);
		if (!collectBallPositionsAndCentroid(sourcePositions, center))
		{
			return;
		}

		pushUndoState();
		if (m_isRelaxing)
		{
			m_isRelaxing = false;
			m_relaxationVelocities.clear();
		}

		applyRotationFromPositions(sourcePositions, center, angleDeg);
	}

	void ClusterEditor::resetRotateDragState()
	{
		m_isRotatingDrag = false;
		m_hasRotateUndo = false;
		m_rotateDragAngleDeg = 0.0f;
		m_rotateStartPositions.clear();
	}

	void ClusterEditor::centerClusters(bool recordUndo)
	{
		if (m_balls.empty())
		{
			return;
		}

		// Don't shift if any ball is fixed
		for (const BallInfo& ball : m_balls)
		{
			if (m_tempRegistry->hasComponent<RigidBody2D>(ball.entity) &&
				m_tempRegistry->getComponent<RigidBody2D>(ball.entity).isFixed)
			{
				return;
			}
		}

		std::vector<vec2> positions;
		vec2 centroid(0.0f);
		if (!collectBallPositionsAndCentroid(positions, centroid))
		{
			return;
		}

		if (recordUndo)
		{
			pushUndoState();
		}

		for (vec2& p : positions)
		{
			p -= centroid;
		}
		writeBallPositionsToECS(positions);
	}

	void ClusterEditor::startRelaxation()
	{
		if (m_isSimulating)
		{
			setSimulation(false);
		}

		if (m_balls.empty())
		{
			return;
		}

		pushUndoState();
		centerClusters(false);
		m_isRelaxing = true;
		m_relaxationStable = false;
		m_relaxationStableFrames = 0;
		m_relaxationStepCount = 0;
		m_relaxationMaxDrift = 0.0f;
		m_relaxationVelocities.clear();
	}

	void ClusterEditor::centerAndRelaxClusters()
	{
		startRelaxation();
	}

	bool ClusterEditor::isBallFixed(Entity ent) const
	{
		return m_tempRegistry != nullptr && m_tempRegistry->hasComponent<RigidBody2D>(ent) &&
			   m_tempRegistry->getComponent<RigidBody2D>(ent).isFixed;
	}

	ClusterEditor::ConflictStats ClusterEditor::computeConstraintConflictStats() const
	{
		ConflictStats stats;
		for (const DistanceLink& link : m_links)
		{
			if (!hasTransform(link.a) || !hasTransform(link.b))
			{
				continue;
			}
			const float lenErr = std::abs(getLinkCurrentDistance(link) - link.restDistance);
			const float minDist = minAllowedLinkDistance(link.type);
			const float minErr = (link.restDistance < minDist - 0.01f) ? (minDist - link.restDistance) : 0.0f;
			const float err = (std::max)(lenErr, minErr);
			if (err > 0.01f)
			{
				++stats.strainedLinks;
			}
			stats.maxError = (std::max)(stats.maxError, err);
		}

		constexpr float OVERLAP_TOL_SQ = (BALL_DIAMETER - 0.01f) * (BALL_DIAMETER - 0.01f);
		for (size_t i = 0; i < m_balls.size(); ++i)
		{
			const Entity entA = m_balls[i].entity;
			if (!hasTransform(entA))
			{
				continue;
			}
			const bool fixedA = isBallFixed(entA);
			const auto& tA = m_tempRegistry->getComponent<Transform>(entA);
			const vec2 posA(tA.position.x, tA.position.y);

			for (size_t j = i + 1; j < m_balls.size(); ++j)
			{
				const Entity entB = m_balls[j].entity;
				if (!hasTransform(entB))
				{
					continue;
				}
				if (fixedA && isBallFixed(entB))
				{
					continue;
				}
				const auto& tB = m_tempRegistry->getComponent<Transform>(entB);
				const vec2 posB(tB.position.x, tB.position.y);
				if (glm::length2(posB - posA) < OVERLAP_TOL_SQ)
				{
					++stats.overlappingPairs;
				}
			}
		}
		return stats;
	}

	void ClusterEditor::applyAllCurrentDistances(bool recordUndo)
	{
		if (m_links.empty())
		{
			return;
		}
		if (recordUndo)
		{
			pushUndoState();
		}
		if (m_isRelaxing)
		{
			m_isRelaxing = false;
			m_relaxationVelocities.clear();
		}
		for (DistanceLink& link : m_links)
		{
			resizeLinkToCurrentDistance(link);
		}
		m_syncedLinkDist = -1.0f;
	}

	void ClusterEditor::relaxConstraintDistances()
	{
		solveDistanceLayout(false);
	}

	void ClusterEditor::minimizeConstraintDistances()
	{
		solveDistanceLayout(true);
	}

	void ClusterEditor::solveDistanceLayout(bool minimizeMode)
	{
		if (m_tempRegistry == nullptr || m_balls.size() < 2)
		{
			return;
		}

		pushUndoState();

		if (m_isRelaxing)
		{
			m_isRelaxing = false;
			m_relaxationVelocities.clear();
		}

		const size_t n = m_balls.size();
		std::vector<vec2> positions(n, vec2(0.0f));
		std::vector<bool> isFixed(n, false);
		std::unordered_map<Entity, size_t> entityToIndex;
		entityToIndex.reserve(n);

		vec2 initialFreeCentroid(0.0f);
		size_t freeCount = 0;
		for (size_t i = 0; i < n; ++i)
		{
			const Entity ent = m_balls[i].entity;
			entityToIndex[ent] = i;
			if (hasTransform(ent))
			{
				const auto& t = m_tempRegistry->getComponent<Transform>(ent);
				positions[i] = vec2(t.position.x, t.position.y);
			}
			if (isBallFixed(ent))
			{
				isFixed[i] = true;
			}
			else
			{
				initialFreeCentroid += positions[i];
				++freeCount;
			}
		}

		struct SolverLink
		{
			size_t ia = 0;
			size_t ib = 0;
			float restDistance = 1.0f;
			float weight = 1.0f;
		};

		std::vector<SolverLink> solverLinks;
		solverLinks.reserve(m_links.size());
		std::vector<bool> hasAnyLink(n, false);

		for (const DistanceLink& link : m_links)
		{
			auto itA = entityToIndex.find(link.a);
			auto itB = entityToIndex.find(link.b);
			if (itA == entityToIndex.end() || itB == entityToIndex.end() || itA->second == itB->second)
			{
				continue;
			}
			const size_t ia = itA->second;
			const size_t ib = itB->second;
			const float weight = (link.type == LinkType::Distance) ? 1.0f : (std::max)(0.01f, getLinkStiffness(link));
			// Rigidbodies cannot rest closer than touching diameter 1.0 without colliding.
			solverLinks.push_back({ia, ib, (std::max)(link.restDistance, BALL_DIAMETER), weight});
			hasAnyLink[ia] = true;
			hasAnyLink[ib] = true;
		}

		auto resolveNonOverlapContacts = [&](int passes)
		{
			for (int p = 0; p < passes; ++p)
			{
				for (size_t i = 0; i < n; ++i)
				{
					for (size_t j = i + 1; j < n; ++j)
					{
						if (isFixed[i] && isFixed[j])
						{
							continue;
						}
						const vec2 diff = positions[j] - positions[i];
						const float distSq = glm::length2(diff);
						if (distSq >= BALL_DIAMETER * BALL_DIAMETER)
						{
							continue;
						}
						float dist = std::sqrt(distSq);
						vec2 dir;
						if (dist < 1e-4f)
						{
							const float angle = static_cast<float>(i * 2.3999632f + j);
							dir = vec2(std::cos(angle), std::sin(angle));
							dist = 1e-4f;
						}
						else
						{
							dir = diff / dist;
						}
						const float overlap = BALL_DIAMETER - dist;
						if (isFixed[i])
						{
							positions[j] += dir * overlap;
						}
						else if (isFixed[j])
						{
							positions[i] -= dir * overlap;
						}
						else
						{
							positions[i] -= dir * (0.5f * overlap);
							positions[j] += dir * (0.5f * overlap);
						}
					}
				}
			}
		};

		if (freeCount > 0)
		{
			initialFreeCentroid /= static_cast<float>(freeCount);

			std::vector<vec2> prevPositions(n);
			std::vector<vec2> sumDisps(n, vec2(0.0f));
			std::vector<float> sumWeights(n, 0.0f);

			const int maxIters = minimizeMode ? 400 : 300;
			constexpr float STEP_DAMPING = 0.5f;
			constexpr float CONVERGE_EPS = 1e-4f;

			for (int iter = 0; iter < maxIters; ++iter)
			{
				prevPositions = positions;
				std::fill(sumDisps.begin(), sumDisps.end(), vec2(0.0f));
				std::fill(sumWeights.begin(), sumWeights.end(), 0.0f);

				auto accumulatePair =
					[&](size_t ia, size_t ib, vec2 diff, float targetDist, float weight, float fallbackSeed)
				{
					float dist = glm::length(diff);
					vec2 dir;
					if (dist < 1e-4f)
					{
						dir = vec2(std::cos(fallbackSeed), std::sin(fallbackSeed));
						dist = 1e-4f;
					}
					else
					{
						dir = diff / dist;
					}

					const float err = dist - targetDist;
					const float wA = isFixed[ia] ? 0.0f : 1.0f;
					const float wB = isFixed[ib] ? 0.0f : 1.0f;
					const vec2 corr = dir * (err / (wA + wB)) * weight;
					if (!isFixed[ia])
					{
						sumDisps[ia] += corr * wA;
						sumWeights[ia] += weight;
					}
					if (!isFixed[ib])
					{
						sumDisps[ib] -= corr * wB;
						sumWeights[ib] += weight;
					}
				};

				for (size_t li = 0; li < solverLinks.size(); ++li)
				{
					const SolverLink& sl = solverLinks[li];
					if (isFixed[sl.ia] && isFixed[sl.ib])
					{
						continue;
					}
					const vec2 diff = positions[sl.ib] - positions[sl.ia];
					if (minimizeMode)
					{
						if (glm::length2(diff) > BALL_DIAMETER * BALL_DIAMETER)
						{
							accumulatePair(sl.ia, sl.ib, diff, BALL_DIAMETER, 1.0f,
										   static_cast<float>(li) * 2.3999632f);
						}
					}
					else
					{
						accumulatePair(sl.ia, sl.ib, diff, sl.restDistance, sl.weight,
									   static_cast<float>(li) * 2.3999632f);
					}
				}

				if (minimizeMode)
				{
					for (size_t i = 0; i < n; ++i)
					{
						if (!isFixed[i] && !hasAnyLink[i])
						{
							constexpr float LOOSE_WEIGHT = 0.25f;
							sumDisps[i] += (initialFreeCentroid - positions[i]) * LOOSE_WEIGHT;
							sumWeights[i] += LOOSE_WEIGHT;
						}
					}
				}

				for (size_t i = 0; i < n; ++i)
				{
					if (isFixed[i] || sumWeights[i] <= 0.0f)
					{
						continue;
					}
					positions[i] += (sumDisps[i] / sumWeights[i]) * STEP_DAMPING;
				}

				// Separate all overlapping bodies (including linked pairs) back to touching diameter 1.0.
				resolveNonOverlapContacts(minimizeMode ? 4 : 2);

				float maxMove = 0.0f;
				for (size_t i = 0; i < n; ++i)
				{
					maxMove = (std::max)(maxMove, glm::length(positions[i] - prevPositions[i]));
				}
				if (maxMove < CONVERGE_EPS)
				{
					break;
				}
			}

			resolveNonOverlapContacts(8);

			if (freeCount == n)
			{
				vec2 finalCentroid(0.0f);
				for (size_t i = 0; i < n; ++i)
				{
					finalCentroid += positions[i];
				}
				finalCentroid /= static_cast<float>(n);
				const vec2 shift = initialFreeCentroid - finalCentroid;
				for (size_t i = 0; i < n; ++i)
				{
					positions[i] += shift;
				}
			}
		}

		writeBallPositionsToECS(positions);
		applyAllCurrentDistances(false);
		m_relaxationStable = true;
		WeirdEngine::Logger::log(minimizeMode
									 ? "[ClusterEditor] Minimized cluster distances cleanly without overlap."
									 : "[ClusterEditor] Relaxed constraint distances to feasible equilibrium.");
	}

	void ClusterEditor::stepRelaxation(float deltaTime)
	{
		if (m_balls.empty())
		{
			m_isRelaxing = false;
			return;
		}

		const size_t n = m_balls.size();
		std::vector<vec2> positions(n);
		std::vector<bool> isFixed(n, false);
		std::unordered_map<Entity, size_t> entityToIndex;

		for (size_t i = 0; i < n; ++i)
		{
			entityToIndex[m_balls[i].entity] = i;
			if (hasTransform(m_balls[i].entity))
			{
				const auto& t = m_tempRegistry->getComponent<Transform>(m_balls[i].entity);
				positions[i] = vec2(t.position.x, t.position.y);
			}
			if (m_tempRegistry->hasComponent<RigidBody2D>(m_balls[i].entity))
			{
				isFixed[i] = m_tempRegistry->getComponent<RigidBody2D>(m_balls[i].entity).isFixed;
			}
		}

		std::vector<vec2> forces(n, vec2(0.0f));

		// 1. Pairwise repulsion between rigid bodies
		for (size_t i = 0; i < n; ++i)
		{
			for (size_t j = i + 1; j < n; ++j)
			{
				const bool linked = linkExists(m_balls[i].entity, m_balls[j].entity);
				vec2 diff = positions[i] - positions[j];
				float dist = glm::length(diff);
				vec2 dir;
				if (dist < 0.0001f)
				{
					float angle = static_cast<float>(i * 2.3999632f + j);
					dir = vec2(std::cos(angle), std::sin(angle));
					dist = 0.0001f;
				}
				else
				{
					dir = diff / dist;
				}

				if (!linked)
				{
					float repForce = 0.0f;
					// Overlap spring force if balls penetrate
					if (dist < 1.0f)
					{
						repForce += 15.0f * (1.0f - dist);
					}
					// Non-bonded Coulomb-like repulsion
					constexpr float maxRepDist = 15.0f;
					if (dist < maxRepDist)
					{
						repForce += m_repulsionStrength / (dist * dist + 0.1f);
					}

					if (!isFixed[i])
					{
						forces[i] += dir * repForce;
					}
					if (!isFixed[j])
					{
						forces[j] -= dir * repForce;
					}
				}
				else
				{
					// For linked balls, prevent severe core penetration
					if (dist < 0.8f)
					{
						float overlapForce = 15.0f * (0.8f - dist);
						if (!isFixed[i])
						{
							forces[i] += dir * overlapForce;
						}
						if (!isFixed[j])
						{
							forces[j] -= dir * overlapForce;
						}
					}
				}
			}
		}

		// 2. Link restorative forces
		for (const auto& link : m_links)
		{
			auto itA = entityToIndex.find(link.a);
			auto itB = entityToIndex.find(link.b);
			if (itA == entityToIndex.end() || itB == entityToIndex.end())
			{
				continue;
			}
			size_t ia = itA->second;
			size_t ib = itB->second;

			vec2 diff = positions[ia] - positions[ib];
			float dist = glm::length(diff);
			vec2 dir;
			if (dist < 0.0001f)
			{
				dir = vec2(1.0f, 0.0f);
				dist = 0.0001f;
			}
			else
			{
				dir = diff / dist;
			}

			float deltaDist = dist - link.restDistance;

			if (link.type == LinkType::Spring)
			{
				float springK = SPRING_STIFFNESS * 20.0f;
				float f = -springK * deltaDist;
				if (!isFixed[ia])
				{
					forces[ia] += dir * f;
				}
				if (!isFixed[ib])
				{
					forces[ib] -= dir * f;
				}
			}
			else
			{
				float distK = CONSTRAINT_STIFFNESS * 40.0f;
				float f = -distK * deltaDist;
				if (!isFixed[ia])
				{
					forces[ia] += dir * f;
				}
				if (!isFixed[ib])
				{
					forces[ib] -= dir * f;
				}
			}
		}

		// 3. Overdamped integration
		const float dt = (std::clamp)(deltaTime, 0.001f, 0.033f) * m_relaxationSpeed;
		constexpr float maxStep = 0.08f;
		float maxDrift = 0.0f;

		for (size_t i = 0; i < n; ++i)
		{
			if (isFixed[i])
			{
				continue;
			}

			Entity ent = m_balls[i].entity;
			vec2 vel = m_relaxationVelocities[ent];
			vel += forces[i] * dt;
			vel *= (std::max)(0.0f, 1.0f - 8.0f * dt);

			vec2 disp = vel * dt;
			float stepLen = glm::length(disp);
			if (stepLen > maxStep)
			{
				disp = (disp / stepLen) * maxStep;
				vel = disp / dt;
			}

			positions[i] += disp;
			m_relaxationVelocities[ent] = vel;
			maxDrift = (std::max)(maxDrift, stepLen);
		}

		// 4. DistanceConstraint position-based correction pass
		for (const auto& link : m_links)
		{
			if (link.type != LinkType::Distance)
			{
				continue;
			}
			auto itA = entityToIndex.find(link.a);
			auto itB = entityToIndex.find(link.b);
			if (itA == entityToIndex.end() || itB == entityToIndex.end())
			{
				continue;
			}
			size_t ia = itA->second;
			size_t ib = itB->second;

			vec2 diff = positions[ia] - positions[ib];
			float dist = glm::length(diff);
			if (dist < 0.0001f)
			{
				continue;
			}
			vec2 dir = diff / dist;
			float error = dist - link.restDistance;
			constexpr float correctionRate = 0.5f;

			if (!isFixed[ia] && !isFixed[ib])
			{
				positions[ia] -= dir * (0.5f * error * correctionRate);
				positions[ib] += dir * (0.5f * error * correctionRate);
			}
			else if (!isFixed[ia])
			{
				positions[ia] -= dir * (error * correctionRate);
			}
			else if (!isFixed[ib])
			{
				positions[ib] += dir * (error * correctionRate);
			}
		}

		// 5. Keep centroid at origin if no fixed balls
		bool anyFixed = false;
		for (size_t i = 0; i < n; ++i)
		{
			if (isFixed[i])
			{
				anyFixed = true;
				break;
			}
		}

		if (!anyFixed)
		{
			vec2 centroid(0.0f);
			for (size_t i = 0; i < n; ++i)
			{
				centroid += positions[i];
			}
			centroid /= static_cast<float>(n);

			for (size_t i = 0; i < n; ++i)
			{
				positions[i] -= centroid;
			}
		}

		// 6. Write back positions to ECS
		for (size_t i = 0; i < n; ++i)
		{
			Entity ent = m_balls[i].entity;
			if (hasTransform(ent))
			{
				auto& t = m_tempRegistry->getComponent<Transform>(ent);
				t.position.x = positions[i].x;
				t.position.y = positions[i].y;
				m_tempRegistry->setComponentDirty(t);
			}
			if (m_tempRegistry->hasComponent<RigidBody2D>(ent))
			{
				auto& rb = m_tempRegistry->getComponent<RigidBody2D>(ent);
				rb.velocity = vec2(0.0f);
				m_tempRegistry->setComponentDirty(rb);
			}
		}
		if (m_tempRegistry)
		{
			ShapeBindingSystem::update(*m_tempRegistry);
		}

		// 7. Convergence check
		m_relaxationMaxDrift = maxDrift;
		m_relaxationStepCount++;

		constexpr float STABILITY_DRIFT_THRESHOLD = 0.0015f;
		if (maxDrift < STABILITY_DRIFT_THRESHOLD)
		{
			m_relaxationStableFrames++;
			if (m_relaxationStableFrames >= 25)
			{
				m_isRelaxing = false;
				m_relaxationStable = true;
				m_relaxationVelocities.clear();
				WeirdEngine::Logger::log("[ClusterEditor] Cluster reached stable relaxed position in " +
										 std::to_string(m_relaxationStepCount) + " steps.");
			}
		}
		else
		{
			m_relaxationStableFrames = 0;
			m_relaxationStable = false;
		}

		if (m_relaxationStepCount >= 600)
		{
			m_isRelaxing = false;
			m_relaxationStable = true;
			m_relaxationVelocities.clear();
			WeirdEngine::Logger::log("[ClusterEditor] Cluster relaxation finished (max steps reached).");
		}
	}

	void ClusterEditor::fitClustersToGrid()
	{
		if (!gridEnabled() || m_balls.empty())
		{
			return;
		}

		pushUndoState();

		for (const BallInfo& ball : m_balls)
		{
			snapBallToGrid(ball);
		}

		// Snap positions changed the geometry: resize every link to match it.
		applyAllCurrentDistances(false);
	}

	void ClusterEditor::snapBallToGrid(const ClusterEditor::BallInfo& ball)
	{
		if (!hasTransform(ball.entity))
		{
			return;
		}

		auto& t = m_tempRegistry->getComponent<Transform>(ball.entity);
		const vec2 snapped = snapToGrid(vec2(t.position.x, t.position.y), ball.entity);
		t.position.x = snapped.x;
		t.position.y = snapped.y;
		m_tempRegistry->setComponentDirty(t);

		if (m_tempRegistry->hasComponent<RigidBody2D>(ball.entity))
		{
			auto& rb = m_tempRegistry->getComponent<RigidBody2D>(ball.entity);
			rb.velocity = vec2(0.0f);
			m_tempRegistry->setComponentDirty(rb);
		}
		if (m_tempRegistry)
		{
			ShapeBindingSystem::update(*m_tempRegistry);
		}
	}

	vec2 ClusterEditor::computeBallCentroid() const
	{
		vec2 center(0.0f);
		size_t count = 0;
		for (const auto& b : m_balls)
		{
			if (hasTransform(b.entity))
			{
				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				center += vec2(t.position.x, t.position.y);
				++count;
			}
		}
		return (count > 0) ? (center / static_cast<float>(count)) : vec2(0.0f);
	}

} // namespace WeirdEngine::Tools

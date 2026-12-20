#include "LegIk.h"

#include "Ground.h"
#include "MeshToe.h"
#include "Planting.h"
#include "Util.h"
#include "Vec.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <excpt.h>
#include <format>
#include <string>

namespace FoS
{
	namespace
	{
		constexpr float kMaxCorrection = 40.0f;
		constexpr float kTeleportUnits = 60.0f;
		constexpr float kRestLift = 7.0f;
		constexpr float kFadeRange = 15.0f;
		constexpr float kMinCorrection = 0.5f;
		constexpr float kMaxKneeExtension = 3.0f;
		constexpr float kAxisTrust = 0.35f;
		constexpr float kAxisAlign = 0.10f;
		constexpr float kMaxReachAdjust = 0.40f;
		constexpr int   kBoneCap = 512;

		constexpr std::uint64_t kOutputWfmEntry = 0x14;  // int16 offset of the worldFromModel transform
		constexpr std::uint32_t kSweepMask = 0x3FF;
		constexpr std::uint32_t kStaleAge = 0x1000;

		constexpr std::uint64_t kTrackTable = 0x10;
		constexpr std::uint64_t kTrackEntryBytes = 0x10;
		constexpr int           kPoseTrack = 2;
		constexpr int           kGainsTrack = 11;

		constexpr float kMaxPitch = 0.45f;
		constexpr float kMinPitch = 0.02f;
		constexpr float kMaxPelvisDrop = 20.0f;
		constexpr float kMinPelvisDrop = 0.5f;
		constexpr float kBendTie = 0.05f;

		float SmoothStep(float a_current, float a_wanted, float a_ms, float a_dt)
		{
			if (a_ms <= 1.0f) {
				return a_wanted;
			}
			return a_current + (a_wanted - a_current) * (1.0f - std::exp(-a_dt / (a_ms * 0.001f)));
		}

		struct LegJob
		{
			std::int16_t hip;
			std::int16_t knee;
			std::int16_t ankle;
			float        lift;
			float        pitch;
			float        minAnkleH;
			float        maxAnkleH;
			float        toeDir[3];
			float        target[3];
			float        animPos[3];
			float        animRot[4];
			float        kneeAxisLocal[3];
			bool         hasKneeAxis;
			bool         apply;
			std::int16_t legIndex;
		};

		// body alignment input for quadrupeds, gathered in SolveOnPose
		struct AlignCtx
		{
			bool  enabled;
			bool  haveData;
			bool  quadNarrow;
			float fwdFrac;
			float sideFrac;
			float modelFwd[3];
			float modelRight[3];
			float gain;
			float alignQ[4];  // accumulated model-space body tilt (in/out)
			float pts[rig::kMaxLegs][3];
			float normals[rig::kMaxLegs][3];
			int   count;
		};

		int BoneLca(const std::int16_t* a_parents, int a, int b)
		{
			auto depth = [a_parents](int bone) {
				int d = 0;
				for (int x = bone; x >= 0; x = a_parents[x]) {
					++d;
				}
				return d;
			};
			int da = depth(a);
			int db = depth(b);
			while (da > db && a >= 0) {
				a = a_parents[a];
				--da;
			}
			while (db > da && b >= 0) {
				b = a_parents[b];
				--db;
			}
			while (a >= 0 && b >= 0 && a != b) {
				a = a_parents[a];
				b = a_parents[b];
			}
			return a == b ? a : -1;
		}

		float Q3Dot(const float* a, const float* b)
		{
			return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		}

		void Q3Cross(const float* a, const float* b, float* out)
		{
			out[0] = a[1] * b[2] - a[2] * b[1];
			out[1] = a[2] * b[0] - a[0] * b[2];
			out[2] = a[0] * b[1] - a[1] * b[0];
		}

		float Q3Len(const float* a)
		{
			return std::sqrt(Q3Dot(a, a));
		}

		void QMul(const float* a, const float* b, float* out)
		{
			const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
			const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
			const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
			const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
			out[0] = x;
			out[1] = y;
			out[2] = z;
			out[3] = w;
		}

		void QConj(const float* a, float* out)
		{
			out[0] = -a[0];
			out[1] = -a[1];
			out[2] = -a[2];
			out[3] = a[3];
		}

		void QRotate(const float* q, const float* v, float* out)
		{
			float t[3];
			Q3Cross(q, v, t);
			t[0] *= 2.0f;
			t[1] *= 2.0f;
			t[2] *= 2.0f;
			float c[3];
			Q3Cross(q, t, c);
			out[0] = v[0] + q[3] * t[0] + c[0];
			out[1] = v[1] + q[3] * t[1] + c[1];
			out[2] = v[2] + q[3] * t[2] + c[2];
		}

		void QAxisAngle(const float* axis, float angle, float* out)
		{
			const float h = angle * 0.5f;
			const float s = std::sin(h);
			out[0] = axis[0] * s;
			out[1] = axis[1] * s;
			out[2] = axis[2] * s;
			out[3] = std::cos(h);
		}

		void QNormalize(float* q)
		{
			const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
			if (len > 1e-6f) {
				q[0] /= len;
				q[1] /= len;
				q[2] /= len;
				q[3] /= len;
			}
		}

		float SafeAcos(float a_cos)
		{
			return std::acos(std::clamp(a_cos, -1.0f, 1.0f));
		}

		bool Q3Normalize(float* a)
		{
			const float len = Q3Len(a);
			if (len < 1e-6f) {
				return false;
			}
			a[0] /= len;
			a[1] /= len;
			a[2] /= len;
			return true;
		}

		// hkQuaternionUtil::setShortestRotation between unit vectors (SkyrimSE 0x3f3120)
		void QShortestRotation(const float* from, const float* to, float* out)
		{
			const float c = Q3Dot(from, to);
			if (c > 0.99999f) {
				out[0] = out[1] = out[2] = 0.0f;
				out[3] = 1.0f;
				return;
			}
			if (c < -0.99999f) {
				float perp[3] = { -from[1], from[0], 0.0f };
				if (!Q3Normalize(perp)) {
					perp[0] = 1.0f;
					perp[1] = perp[2] = 0.0f;
				}
				out[0] = perp[0];
				out[1] = perp[1];
				out[2] = perp[2];
				out[3] = 0.0f;
				return;
			}
			const float w = std::sqrt((1.0f + c) * 0.5f);
			float       cr[3];
			Q3Cross(from, to, cr);
			const float k = 0.5f / w;
			out[0] = cr[0] * k;
			out[1] = cr[1] * k;
			out[2] = cr[2] * k;
			out[3] = w;
			QNormalize(out);
		}

		// slerp a direction from horizontal toward its aligned value by fraction (vanilla 0xabc930)
		void BlendDirection(float a_fraction, const float* a_horizontal, float* a_dir)
		{
			if (a_fraction >= 1.0f) {
				return;
			}
			float q[4];
			QShortestRotation(a_horizontal, a_dir, q);
			const float aw = std::fabs(q[3]);
			const float angle = aw < 1.0f ? 2.0f * std::acos(aw) : 0.0f;
			if (angle <= 0.0f) {
				a_dir[0] = a_horizontal[0];
				a_dir[1] = a_horizontal[1];
				a_dir[2] = a_horizontal[2];
				return;
			}
			float axis[3] = { q[0], q[1], q[2] };
			if (!Q3Normalize(axis)) {
				return;
			}
			if (q[3] < 0.0f) {
				axis[0] = -axis[0];
				axis[1] = -axis[1];
				axis[2] = -axis[2];
			}
			float r[4];
			QAxisAngle(axis, a_fraction * angle, r);
			float blended[3];
			QRotate(r, a_horizontal, blended);
			if (Q3Normalize(blended)) {
				a_dir[0] = blended[0];
				a_dir[1] = blended[1];
				a_dir[2] = blended[2];
			}
		}

		bool Invert3x3(const float m[3][3], float out[3][3])
		{
			const float det =
				m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
				m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
				m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
			if (std::fabs(det) < 1e-6f) {
				return false;
			}
			const float inv = 1.0f / det;
			out[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * inv;
			out[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inv;
			out[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inv;
			out[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * inv;
			out[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inv;
			out[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inv;
			out[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * inv;
			out[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inv;
			out[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inv;
			return true;
		}

		// least-squares plane through contact points; normal oriented up (vanilla 0xabbe50)
		bool PlaneFitUp(const float (*pts)[3], int n, float* outUp)
		{
			const float upHint[3] = { 0.0f, 0.0f, 1.0f };
			const float e[3] = { 1.0f, 0.0f, 0.0f };
			float       v[3], u[3];
			Q3Cross(e, upHint, v);
			if (!Q3Normalize(v)) {
				return false;
			}
			Q3Cross(upHint, v, u);
			if (!Q3Normalize(u)) {
				return false;
			}
			float c[3] = {};
			for (int i = 0; i < n; ++i) {
				c[0] += pts[i][0];
				c[1] += pts[i][1];
				c[2] += pts[i][2];
			}
			c[0] /= n;
			c[1] /= n;
			c[2] /= n;
			float Saa = 0, Sab = 0, Sa = 0, Sbb = 0, Sb = 0, Sah = 0, Sbh = 0, Sh = 0;
			for (int i = 0; i < n; ++i) {
				const float d[3] = { pts[i][0] - c[0], pts[i][1] - c[1], pts[i][2] - c[2] };
				const float a = Q3Dot(u, d);
				const float b = Q3Dot(v, d);
				const float h = Q3Dot(upHint, d);
				Saa += a * a;
				Sab += a * b;
				Sa += a;
				Sbb += b * b;
				Sb += b;
				Sah += a * h;
				Sbh += b * h;
				Sh += h;
			}
			const float M[3][3] = {
				{ Saa, Sab, Sa },
				{ Sab, Sbb, Sb },
				{ Sa, Sb, static_cast<float>(n) }
			};
			float Mi[3][3];
			if (!Invert3x3(M, Mi)) {
				return false;
			}
			const float A = Mi[0][0] * Sah + Mi[0][1] * Sbh + Mi[0][2] * Sh;
			const float B = Mi[1][0] * Sah + Mi[1][1] * Sbh + Mi[1][2] * Sh;
			float       d1[3] = { u[0] + A * upHint[0], u[1] + A * upHint[1], u[2] + A * upHint[2] };
			float       d2[3] = { v[0] + B * upHint[0], v[1] + B * upHint[1], v[2] + B * upHint[2] };
			if (!Q3Normalize(d1) || !Q3Normalize(d2)) {
				return false;
			}
			Q3Cross(d2, d1, outUp);
			if (!Q3Normalize(outUp)) {
				return false;
			}
			if (outUp[2] < 0.0f) {
				outUp[0] = -outUp[0];
				outUp[1] = -outUp[1];
				outUp[2] = -outUp[2];
			}
			return true;
		}

		// regression-line pitch through contact points in the fwd/up plane (vanilla 0xabc520)
		bool FitForwardLine(const float (*pts)[3], int n, const float* fwdAxis, float* outDir)
		{
			const float upAxis[3] = { 0.0f, 0.0f, 1.0f };
			float       c[3] = {};
			for (int i = 0; i < n; ++i) {
				c[0] += pts[i][0];
				c[1] += pts[i][1];
				c[2] += pts[i][2];
			}
			c[0] /= n;
			c[1] /= n;
			c[2] /= n;
			float Sa = 0, Sb = 0, Sab = 0, Saa = 0;
			for (int i = 0; i < n; ++i) {
				const float d[3] = { pts[i][0] - c[0], pts[i][1] - c[1], pts[i][2] - c[2] };
				const float a = Q3Dot(fwdAxis, d);
				const float b = Q3Dot(upAxis, d);
				Sa += a;
				Sb += b;
				Sab += a * b;
				Saa += a * a;
			}
			const float denom = static_cast<float>(n) * Saa - Sa * Sa;
			if (denom == 0.0f) {
				return false;
			}
			const float slope = (static_cast<float>(n) * Sab - Sa * Sb) / denom;
			outDir[0] = fwdAxis[0] + slope * upAxis[0];
			outDir[1] = fwdAxis[1] + slope * upAxis[1];
			outDir[2] = fwdAxis[2] + slope * upAxis[2];
			if (!Q3Normalize(outDir)) {
				return false;
			}
			if (Q3Dot(outDir, fwdAxis) < 0.0f) {
				outDir[0] = -outDir[0];
				outDir[1] = -outDir[1];
				outDir[2] = -outDir[2];
			}
			return true;
		}

		// pitch/roll limiter by the driver-info align fractions (vanilla 0xabb6f0)
		void LimitUp(const float* q, const AlignCtx& a, float* upWS)
		{
			if (!(a.fwdFrac < 1.0f || a.sideFrac < 1.0f)) {
				return;
			}
			const float worldUp[3] = { 0.0f, 0.0f, 1.0f };
			const float modelUp[3] = { 0.0f, 0.0f, 1.0f };
			float       curUp[3];
			QRotate(q, modelUp, curUp);
			Q3Normalize(curUp);

			float alignedQ[4] = { q[0], q[1], q[2], q[3] };
			if (std::fabs(upWS[0] - curUp[0]) > 0.001f || std::fabs(upWS[1] - curUp[1]) > 0.001f ||
				std::fabs(upWS[2] - curUp[2]) > 0.001f) {
				float dq[4];
				QShortestRotation(curUp, upWS, dq);
				QMul(dq, q, alignedQ);
				QNormalize(alignedQ);
			}
			float alignedSide[3], alignedFwd[3], currentSide[3];
			QRotate(alignedQ, a.modelRight, alignedSide);
			QRotate(alignedQ, a.modelFwd, alignedFwd);
			QRotate(q, a.modelRight, currentSide);
			if (!Q3Normalize(currentSide) || std::fabs(currentSide[2]) > 0.999969f) {
				return;
			}
			float horizFwd[3];
			Q3Cross(worldUp, currentSide, horizFwd);
			if (!Q3Normalize(horizFwd)) {
				return;
			}
			BlendDirection(a.fwdFrac, horizFwd, alignedFwd);
			float horizSide[3];
			Q3Cross(horizFwd, worldUp, horizSide);
			BlendDirection(a.sideFrac, horizSide, alignedSide);
			if (std::fabs(std::fabs(Q3Dot(alignedFwd, alignedSide)) - 1.0f) >= 0.001f) {
				Q3Cross(alignedSide, alignedFwd, upWS);
				Q3Normalize(upWS);
			}
		}

		// terrain target-up for multi-leg rigs (vanilla 0xaba9d0/0xabbe50/0xabac60, roll from
		// averaged leg normals — the sideways-raycast variant is left to the driver-info authors)
		bool ComputeTargetUp(const AlignCtx& a, const float* q, float* outUp)
		{
			if (!a.quadNarrow) {
				if (!PlaneFitUp(a.pts, a.count, outUp)) {
					return false;
				}
				LimitUp(q, a, outUp);
				return true;
			}
			const float worldUp[3] = { 0.0f, 0.0f, 1.0f };
			float       sideWS[3];
			QRotate(q, a.modelRight, sideWS);
			if (!Q3Normalize(sideWS) || std::fabs(sideWS[2]) > 0.999969f) {
				return false;
			}
			float flat[rig::kMaxLegs][3];
			for (int i = 0; i < a.count; ++i) {
				const float d = Q3Dot(sideWS, a.pts[i]);
				flat[i][0] = a.pts[i][0] - d * sideWS[0];
				flat[i][1] = a.pts[i][1] - d * sideWS[1];
				flat[i][2] = a.pts[i][2] - d * sideWS[2];
			}
			float fwdAxis[3];
			const float upHint[3] = { 0.0f, 0.0f, 1.0f };
			Q3Cross(upHint, sideWS, fwdAxis);
			if (!Q3Normalize(fwdAxis)) {
				return false;
			}
			float fwdWS[3];
			if (!FitForwardLine(flat, a.count, fwdAxis, fwdWS)) {
				QRotate(q, a.modelFwd, fwdWS);
				if (!Q3Normalize(fwdWS)) {
					return false;
				}
			}
			float horizFwd[3];
			Q3Cross(worldUp, sideWS, horizFwd);
			if (!Q3Normalize(horizFwd)) {
				return false;
			}
			float horizSide[3];
			Q3Cross(horizFwd, worldUp, horizSide);

			float avgN[3] = {};
			for (int i = 0; i < a.count; ++i) {
				avgN[0] += a.normals[i][0];
				avgN[1] += a.normals[i][1];
				avgN[2] += a.normals[i][2];
			}
			float side[3] = { sideWS[0], sideWS[1], sideWS[2] };
			if (Q3Normalize(avgN) && std::fabs(Q3Dot(avgN, fwdWS)) <= 0.999969f) {
				float rollSide[3];
				Q3Cross(fwdWS, avgN, rollSide);
				if (Q3Normalize(rollSide)) {
					BlendDirection(a.sideFrac, horizSide, rollSide);
					side[0] = rollSide[0];
					side[1] = rollSide[1];
					side[2] = rollSide[2];
				}
			}
			BlendDirection(a.fwdFrac, horizFwd, fwdWS);
			if (std::fabs(Q3Dot(side, fwdWS)) > 0.999969f) {
				return false;
			}
			Q3Cross(side, fwdWS, outUp);
			return Q3Normalize(outUp) && outUp[2] > 0.1f;
		}

		thread_local float t_modelPos[kBoneCap][3];
		thread_local float t_modelRot[kBoneCap][4];

		void MarkTrackValid(std::uint64_t a_data, std::uint16_t a_off, int a_count)
		{
			auto* mask = reinterpret_cast<std::uint32_t*>(
				a_data + a_off + static_cast<std::uint64_t>(a_count) * 0x30);
			const int words = (a_count + 0x20) >> 5;
			for (int w = 0; w < words; ++w) {
				mask[w] = 0xFFFFFFFFu;
			}
		}

		void SetBoneValid(std::uint64_t a_data, std::uint16_t a_off, int a_capacity, int a_bone)
		{
			auto* mask = reinterpret_cast<std::uint32_t*>(
				a_data + a_off + static_cast<std::uint64_t>(a_capacity) * 0x30);
			mask[a_bone >> 5] |= (1u << (a_bone & 31));
		}

		bool RebuildModelPose(const float* a_pose, const std::int16_t* a_parents, int a_boneCount)
		{
			for (int i = 0; i < a_boneCount; ++i) {
				const int p = a_parents[i];
				if (p >= i) {
					return false;
				}
				const float* lp = a_pose + i * 12;
				const float* lq = a_pose + i * 12 + 4;
				if (p < 0) {
					t_modelPos[i][0] = lp[0];
					t_modelPos[i][1] = lp[1];
					t_modelPos[i][2] = lp[2];
					t_modelRot[i][0] = lq[0];
					t_modelRot[i][1] = lq[1];
					t_modelRot[i][2] = lq[2];
					t_modelRot[i][3] = lq[3];
				} else {
					float rotated[3];
					QRotate(t_modelRot[p], lp, rotated);
					t_modelPos[i][0] = t_modelPos[p][0] + rotated[0];
					t_modelPos[i][1] = t_modelPos[p][1] + rotated[1];
					t_modelPos[i][2] = t_modelPos[p][2] + rotated[2];
					QMul(t_modelRot[p], lq, t_modelRot[i]);
				}
			}
			return true;
		}

		int PoseIk(std::uint64_t a_outputPP, const std::int16_t* a_parents, int a_boneCount,
			LegJob* a_jobs, int a_jobCount, float a_pelvisDrop, const AlignCtx* a_align)
		{
			__try {
				const std::uint64_t data = *reinterpret_cast<std::uint64_t*>(a_outputPP);
				if (!data) {
					return -1;
				}
				if (*reinterpret_cast<std::int32_t*>(data + 0x04) < 12) {
					return -3;
				}

				const std::uint64_t gainsEntry = data + kTrackTable + kGainsTrack * kTrackEntryBytes;
				const std::int16_t  gainsCount = *reinterpret_cast<std::int16_t*>(gainsEntry + 0x2);
				const std::int16_t  gainsElem  = *reinterpret_cast<std::int16_t*>(gainsEntry + 0x6);
				if (gainsCount != 12 || gainsElem != 4) {
					return -3;
				}

				const std::uint64_t poseEntry = data + kTrackTable + kPoseTrack * kTrackEntryBytes;
				const std::int16_t  poseCap   = *reinterpret_cast<std::int16_t*>(poseEntry + 0x0);
				const std::int16_t  poseCount = *reinterpret_cast<std::int16_t*>(poseEntry + 0x2);
				const std::int16_t  poseOff   = *reinterpret_cast<std::int16_t*>(poseEntry + 0x4);
				const std::int16_t  poseElem  = *reinterpret_cast<std::int16_t*>(poseEntry + 0x6);
				if (poseCap != a_boneCount || poseElem != 0x30 || poseOff <= 0 || poseCount <= 0) {
					return -3;
				}

				auto* pose = reinterpret_cast<float*>(data + static_cast<std::uint16_t>(poseOff));

				if (!RebuildModelPose(pose, a_parents, a_boneCount)) {
					return -3;
				}

				for (int j = 0; j < a_jobCount; ++j) {
					LegJob& job = a_jobs[j];
					if (job.ankle < 0 || job.ankle >= a_boneCount) {
						continue;
					}
					job.target[0] = t_modelPos[job.ankle][0];
					job.target[1] = t_modelPos[job.ankle][1];
					job.target[2] = t_modelPos[job.ankle][2] + job.lift;
					if (job.maxAnkleH > job.minAnkleH) {
						// authored ankle travel window, same clamp the engine driver applies
						job.target[2] = std::clamp(job.target[2], job.minAnkleH, job.maxAnkleH);
					}
					job.animPos[0] = t_modelPos[job.ankle][0];
					job.animPos[1] = t_modelPos[job.ankle][1];
					job.animPos[2] = t_modelPos[job.ankle][2];
					job.animRot[0] = t_modelRot[job.ankle][0];
					job.animRot[1] = t_modelRot[job.ankle][1];
					job.animRot[2] = t_modelRot[job.ankle][2];
					job.animRot[3] = t_modelRot[job.ankle][3];
				}

				// worldFromModel transform in the output (translation 0x0, rotation 0x10)
				const std::int16_t wfmOff = *reinterpret_cast<std::int16_t*>(data + kOutputWfmEntry);
				auto*              wfmData = wfmOff > 0 ?
				                                 reinterpret_cast<float*>(data + static_cast<std::uint16_t>(wfmOff)) :
				                                 nullptr;

				// body drop: shift the common pelvis bone down (the worldFromModel translation
				// feeds physics, not the rendered NiNode tree — a bone shift is what renders).
				// Guarded so it never lands on the skeleton root, which the engine overrides.
				if (a_pelvisDrop > 0.0f && a_jobCount > 0) {
					int  dropBone = -1;
					bool chainOk = true;
					for (int j = 0; j < a_jobCount; ++j) {
						const std::int16_t hip = a_jobs[j].hip;
						if (hip < 0 || hip >= a_boneCount || a_parents[hip] < 0) {
							chainOk = false;
							break;
						}
						const int pelvis = a_parents[hip];
						if (dropBone < 0) {
							dropBone = pelvis;
						} else if (pelvis != dropBone) {
							chainOk = false;
							break;
						}
					}
					if (chainOk && dropBone >= 0) {
						const int up = a_parents[dropBone];
						if (up >= 0 && a_parents[up] >= 0) {
							dropBone = up;
						}
						const int pp = a_parents[dropBone];
						if (pp >= 0) {
							const float down[3] = { 0.0f, 0.0f, -a_pelvisDrop };
							float       inv[4];
							QConj(t_modelRot[pp], inv);
							float local[3];
							QRotate(inv, down, local);
							float* plp = pose + dropBone * 12;
							plp[0] += local[0];
							plp[1] += local[1];
							plp[2] += local[2];
							SetBoneValid(data, static_cast<std::uint16_t>(poseOff), poseCap, dropBone);
							RebuildModelPose(pose, a_parents, a_boneCount);
						}
					}
				}

				// terrain body alignment for quadrupeds (vanilla alignWorldFromModel step).
				// Applied as an accumulated tilt on the legs' common ancestor bone: the
				// worldFromModel rotation feeds physics, a pose bone is what renders.
				if (a_align && a_align->enabled && wfmData && a_jobCount > 0) {
					AlignCtx&   al = *const_cast<AlignCtx*>(a_align);
					const float q[4] = { wfmData[4], wfmData[5], wfmData[6], wfmData[7] };
					const float worldUp[3] = { 0.0f, 0.0f, 1.0f };

					float targetUp[3] = { worldUp[0], worldUp[1], worldUp[2] };
					if (!al.haveData || !ComputeTargetUp(al, q, targetUp)) {
						targetUp[0] = worldUp[0];
						targetUp[1] = worldUp[1];
						targetUp[2] = worldUp[2];
					}

					// current body up in world, including the accumulated tilt
					const float modelUp[3] = { 0.0f, 0.0f, 1.0f };
					float       tiltedUpMS[3];
					QRotate(al.alignQ, modelUp, tiltedUpMS);
					float curUp[3];
					QRotate(q, tiltedUpMS, curUp);
					Q3Normalize(curUp);

					if (std::fabs(targetUp[0] - curUp[0]) > 0.001f ||
						std::fabs(targetUp[1] - curUp[1]) > 0.001f ||
						std::fabs(targetUp[2] - curUp[2]) > 0.001f) {
						float dq[4];
						QShortestRotation(curUp, targetUp, dq);
						const float aw = std::fabs(dq[3]);
						const float angle = aw < 1.0f ? 2.0f * std::acos(aw) : 0.0f;
						float       axisWS[3] = { dq[0], dq[1], dq[2] };
						if (angle > 1e-4f && Q3Normalize(axisWS)) {
							if (dq[3] < 0.0f) {
								axisWS[0] = -axisWS[0];
								axisWS[1] = -axisWS[1];
								axisWS[2] = -axisWS[2];
							}
							float invQ[4];
							QConj(q, invQ);
							float axisMS[3];
							QRotate(invQ, axisWS, axisMS);
							float step[4];
							QAxisAngle(axisMS, angle * al.gain, step);
							float acc[4];
							QMul(step, al.alignQ, acc);
							QNormalize(acc);
							// safety clamp on the accumulated tilt (30 degrees)
							const float accW = std::fabs(acc[3]);
							if ((accW < 1.0f ? 2.0f * std::acos(accW) : 0.0f) <= 0.5236f) {
								al.alignQ[0] = acc[0];
								al.alignQ[1] = acc[1];
								al.alignQ[2] = acc[2];
								al.alignQ[3] = acc[3];
							}
						}
					}

					// apply the accumulated tilt to the legs' common ancestor
					const float accW = std::fabs(al.alignQ[3]);
					if (accW < 0.999999f) {
						int lca = a_jobs[0].hip;
						for (int j = 1; j < a_jobCount && lca >= 0; ++j) {
							lca = BoneLca(a_parents, lca, a_jobs[j].hip);
						}
						if (lca >= 0) {
							const int up = a_parents[lca];
							if (up >= 0 && a_parents[up] >= 0) {
								lca = up;
							}
							float newModel[4];
							QMul(al.alignQ, t_modelRot[lca], newModel);
							QNormalize(newModel);
							const int p = a_parents[lca];
							float*    lq = pose + lca * 12 + 4;
							if (p < 0) {
								lq[0] = newModel[0];
								lq[1] = newModel[1];
								lq[2] = newModel[2];
								lq[3] = newModel[3];
							} else {
								float invP[4];
								QConj(t_modelRot[p], invP);
								QMul(invP, newModel, lq);
							}
							QNormalize(lq);
							SetBoneValid(data, static_cast<std::uint16_t>(poseOff), poseCap, lca);
							RebuildModelPose(pose, a_parents, a_boneCount);
						}
					}
				}

				int solved = 0;
				for (int j = 0; j < a_jobCount; ++j) {
					LegJob& job = a_jobs[j];
					if (job.hip < 0 || job.knee < 0 || job.ankle < 0 ||
						job.hip >= a_boneCount || job.knee >= a_boneCount || job.ankle >= a_boneCount ||
						job.hip >= poseCount || job.knee >= poseCount || job.ankle >= poseCount) {
						continue;
					}
					const float* A = t_modelPos[job.hip];
					const float* B = t_modelPos[job.knee];
					const float* C = t_modelPos[job.ankle];

					const float thigh[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
					const float shin[3]  = { C[0] - B[0], C[1] - B[1], C[2] - B[2] };
					const float l1 = Q3Len(thigh);
					const float l2 = Q3Len(shin);
					if (l1 < 0.01f || l2 < 0.01f) {
						continue;
					}

					float       kneeNormal[3];
					Q3Cross(thigh, shin, kneeNormal);
					const float nLen = Q3Len(kneeNormal);
					const float sinAngle = nLen / (l1 * l2);
					bool        trusted = true;
					if (sinAngle >= kAxisTrust) {
						kneeNormal[0] /= nLen;
						kneeNormal[1] /= nLen;
						kneeNormal[2] /= nLen;
						float invKnee[4];
						QConj(t_modelRot[job.knee], invKnee);
						QRotate(invKnee, kneeNormal, job.kneeAxisLocal);
						job.hasKneeAxis = true;
					} else if (job.hasKneeAxis) {
						float hinge[3];
						QRotate(t_modelRot[job.knee], job.kneeAxisLocal, hinge);
						if (sinAngle >= kAxisAlign) {
							const float agree = Q3Dot(hinge, kneeNormal) / nLen;
							if (agree < -0.5f) {
								job.kneeAxisLocal[0] = -job.kneeAxisLocal[0];
								job.kneeAxisLocal[1] = -job.kneeAxisLocal[1];
								job.kneeAxisLocal[2] = -job.kneeAxisLocal[2];
								hinge[0] = -hinge[0];
								hinge[1] = -hinge[1];
								hinge[2] = -hinge[2];
							} else if (agree < 0.5f) {
								// stored axis disagrees with the hinge the animation is using —
								// recapture from the pose
								kneeNormal[0] /= nLen;
								kneeNormal[1] /= nLen;
								kneeNormal[2] /= nLen;
								float invKnee[4];
								QConj(t_modelRot[job.knee], invKnee);
								QRotate(invKnee, kneeNormal, job.kneeAxisLocal);
								hinge[0] = kneeNormal[0];
								hinge[1] = kneeNormal[1];
								hinge[2] = kneeNormal[2];
							}
						}
						kneeNormal[0] = hinge[0];
						kneeNormal[1] = hinge[1];
						kneeNormal[2] = hinge[2];
					} else {
						const float up[3] = { 0.0f, 0.0f, 1.0f };
						const float hipToAnkle[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
						Q3Cross(hipToAnkle, up, kneeNormal);
						float fLen = Q3Len(kneeNormal);
						if (fLen < 1e-6f) {
							kneeNormal[0] = 1.0f;
							kneeNormal[1] = 0.0f;
							kneeNormal[2] = 0.0f;
							fLen = 1.0f;
						}
						kneeNormal[0] /= fLen;
						kneeNormal[1] /= fLen;
						kneeNormal[2] /= fLen;
						trusted = false;
					}

					if (!job.apply) {
						continue;
					}

					const float* target = job.target;
					const float  reach[3] = { target[0] - A[0], target[1] - A[1], target[2] - A[2] };
					const float reachLen  = Q3Len(reach);
					if (reachLen < 0.01f) {
						continue;
					}

					// keep the correction within a fraction of the animated reach so a bad
					// target can't slam the leg to full fold or full extension
					const float animVec[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
					const float animReach = Q3Len(animVec);
					float       wanted = std::clamp(reachLen,
                        animReach * (1.0f - kMaxReachAdjust), animReach * (1.0f + kMaxReachAdjust));

					// bend on the plane perpendicular to the hinge, like the engine's solver;
					// with skewed quadruped knee axes the raw segment lengths overestimate reach
					const float tPar = Q3Dot(kneeNormal, thigh);
					const float sPar = Q3Dot(kneeNormal, shin);
					const float Tp[3] = { thigh[0] - tPar * kneeNormal[0], thigh[1] - tPar * kneeNormal[1],
						thigh[2] - tPar * kneeNormal[2] };
					const float Sp[3] = { shin[0] - sPar * kneeNormal[0], shin[1] - sPar * kneeNormal[1],
						shin[2] - sPar * kneeNormal[2] };
					const float p1 = Q3Len(Tp);
					const float p2 = Q3Len(Sp);
					if (p1 < 0.01f || p2 < 0.01f) {
						continue;
					}
					const float res = tPar + sPar;
					float       wantedPlane = std::sqrt(std::max(wanted * wanted - res * res, 0.0f));
					const float minLen = (p1 > p2 ? p1 - p2 : p2 - p1) + 0.1f;
					const float maxLen = p1 + p2 - 0.25f;
					wantedPlane = wantedPlane < minLen ? minLen : (wantedPlane > maxLen ? maxLen : wantedPlane);

					const float negTp[3] = { -Tp[0] / p1, -Tp[1] / p1, -Tp[2] / p1 };
					const float SpN[3] = { Sp[0] / p2, Sp[1] / p2, Sp[2] / p2 };
					const float bendCur = SafeAcos(Q3Dot(negTp, SpN));
					const float bendCap = std::max(bendCur, kMaxKneeExtension);
					const float bendNew = std::min(
						SafeAcos((p1 * p1 + p2 * p2 - wantedPlane * wantedPlane) / (2.0f * p1 * p2)), bendCap);

					float kneeQ[4];
					float bent[3];
					if (trusted) {
						QAxisAngle(kneeNormal, bendCur - bendNew, kneeQ);
						float shinR[3];
						QRotate(kneeQ, shin, shinR);
						bent[0] = B[0] + shinR[0];
						bent[1] = B[1] + shinR[1];
						bent[2] = B[2] + shinR[2];
					} else {
						float kneeQA[4], kneeQB[4];
						QAxisAngle(kneeNormal, bendNew - bendCur, kneeQA);
						QAxisAngle(kneeNormal, bendCur - bendNew, kneeQB);
						float shinA[3], shinB[3];
						QRotate(kneeQA, shin, shinA);
						QRotate(kneeQB, shin, shinB);
						const float ankleA[3] = { B[0] + shinA[0], B[1] + shinA[1], B[2] + shinA[2] };
						const float ankleB[3] = { B[0] + shinB[0], B[1] + shinB[1], B[2] + shinB[2] };
						const float dA[3] = { ankleA[0] - A[0], ankleA[1] - A[1], ankleA[2] - A[2] };
						const float dB[3] = { ankleB[0] - A[0], ankleB[1] - A[1], ankleB[2] - A[2] };
						const float errA = Q3Len(dA) - wanted;
						const float errB = Q3Len(dB) - wanted;
						const float absA = errA < 0 ? -errA : errA;
						const float absB = errB < 0 ? -errB : errB;
						bool        useA;
						if (absA + kBendTie < absB) {
							useA = true;
						} else if (absB + kBendTie < absA) {
							useA = false;
						} else {
							useA = ankleA[1] <= ankleB[1];
						}
						if (useA) {
							kneeQ[0] = kneeQA[0]; kneeQ[1] = kneeQA[1]; kneeQ[2] = kneeQA[2]; kneeQ[3] = kneeQA[3];
							bent[0] = ankleA[0]; bent[1] = ankleA[1]; bent[2] = ankleA[2];
						} else {
							kneeQ[0] = kneeQB[0]; kneeQ[1] = kneeQB[1]; kneeQ[2] = kneeQB[2]; kneeQ[3] = kneeQB[3];
							bent[0] = ankleB[0]; bent[1] = ankleB[1]; bent[2] = ankleB[2];
						}
					}

					const float fromDir[3] = { bent[0] - A[0], bent[1] - A[1], bent[2] - A[2] };
					const float fromLen = Q3Len(fromDir);
					if (fromLen < 0.01f) {
						continue;
					}
					float swingQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
					float swingAxis[3];
					Q3Cross(fromDir, reach, swingAxis);
					const float axLen = Q3Len(swingAxis);
					if (axLen > 1e-6f) {
						swingAxis[0] /= axLen;
						swingAxis[1] /= axLen;
						swingAxis[2] /= axLen;
						QAxisAngle(swingAxis, SafeAcos(Q3Dot(fromDir, reach) / (fromLen * reachLen)), swingQ);
					}

					const int hipParent   = a_parents[job.hip];
					const int kneeParent  = a_parents[job.knee];
					const int ankleParent = a_parents[job.ankle];
					if (hipParent < 0 || kneeParent < 0 || ankleParent < 0) {
						continue;
					}

					float newHipModel[4], newKneeModel[4], tmp[4];
					QMul(swingQ, t_modelRot[job.hip], newHipModel);
					QMul(kneeQ, t_modelRot[job.knee], tmp);
					QMul(swingQ, tmp, newKneeModel);

					float invParent[4];

					QConj(t_modelRot[hipParent], invParent);
					float* hipLocal = pose + job.hip * 12 + 4;
					QMul(invParent, newHipModel, hipLocal);
					QNormalize(hipLocal);

					float kneeParentModel[4];
					QMul(swingQ, t_modelRot[kneeParent], kneeParentModel);
					QConj(kneeParentModel, invParent);
					float* kneeLocal = pose + job.knee * 12 + 4;
					QMul(invParent, newKneeModel, kneeLocal);
					QNormalize(kneeLocal);

					float desiredFoot[4] = {
						t_modelRot[job.ankle][0], t_modelRot[job.ankle][1],
						t_modelRot[job.ankle][2], t_modelRot[job.ankle][3]
					};
					if (job.pitch != 0.0f) {
						float fwd[3];
						QRotate(t_modelRot[job.ankle], job.toeDir, fwd);
						fwd[2] = 0.0f;
						const float fwdLen = Q3Len(fwd);
						if (fwdLen > 1e-4f) {
							fwd[0] /= fwdLen;
							fwd[1] /= fwdLen;
							const float up[3] = { 0.0f, 0.0f, 1.0f };
							float       lateral[3];
							Q3Cross(up, fwd, lateral);
							const float latLen = Q3Len(lateral);
							if (latLen > 1e-4f) {
								lateral[0] /= latLen;
								lateral[1] /= latLen;
								lateral[2] /= latLen;
								float pitchQ[4];
								QAxisAngle(lateral, job.pitch, pitchQ);
								QMul(pitchQ, t_modelRot[job.ankle], desiredFoot);
							}
						}
					}

					float ankleParentModel[4];
					QMul(kneeQ, t_modelRot[ankleParent], tmp);
					QMul(swingQ, tmp, ankleParentModel);
					QConj(ankleParentModel, invParent);
					float* ankleLocal = pose + job.ankle * 12 + 4;
					QMul(invParent, desiredFoot, ankleLocal);
					QNormalize(ankleLocal);

					SetBoneValid(data, static_cast<std::uint16_t>(poseOff), poseCap, job.hip);
					SetBoneValid(data, static_cast<std::uint16_t>(poseOff), poseCap, job.knee);
					SetBoneValid(data, static_cast<std::uint16_t>(poseOff), poseCap, job.ankle);
					++solved;
				}
				return solved;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return -2;
			}
		}

	}

	void LegIk::SolveOnPose(RE::Actor* a_actor, void* a_graph, void* a_driver, void* a_output, const OptionSet& a_opts)
	{
		if (!a_output || !a_graph) {
			return;
		}
		auto* root = a_actor->Get3D();
		if (!root || !a_actor->GetCharController()) {
			return;
		}
		auto* base = a_actor->GetActorBase();
		if (!base || !base->race || !rig::RaceAllowsFootIk(base->race)) {
			return;
		}
		auto* cell = a_actor->GetParentCell();
		auto* world = cell ? cell->GetbhkWorld() : nullptr;
		if (!world) {
			return;
		}

		const bool isPlayer = a_actor == RE::PlayerCharacter::GetSingleton();
		if ((isPlayer && !a_opts.applyToPlayer) || (!isPlayer && !a_opts.applyToNpcs)) {
			return;
		}

		std::scoped_lock guard(_lock);
		const std::uint32_t now = ++_pulse;
		if ((now & kSweepMask) == kSweepMask) {
			std::erase_if(_drivers, [now](const auto& kv) {
				return now - kv.second.stamp > kStaleAge;
			});
		}
		auto& state = _drivers[reinterpret_cast<std::uint64_t>(a_driver)];
		state.stamp = now;
		if (state.unusable) {
			return;
		}

		if (!state.ready) {
			const rig::RigView view = rig::GetView(static_cast<const RE::BShkbAnimationGraph*>(a_graph));
			if (view.access != rig::Access::kOk) {
				return;
			}
			state.parents.resize(kBoneCap);
			std::vector<std::uint64_t> names(kBoneCap);
			const int boneCount = rig::ReadSkeleton(view.skeleton, names.data(), state.parents.data(), kBoneCap);
			if (boneCount < 3 || boneCount > kBoneCap) {
				state.unusable = true;
				return;
			}
			state.boneCount = boneCount;
			state.legCount = view.legCount;
			state.quadNarrow = view.isQuadrupedNarrow;
			state.fwdAlignFraction = std::clamp(view.forwardAlignFraction, 0.0f, 1.0f);
			state.sideAlignFraction = std::clamp(view.sidewaysAlignFraction, 0.0f, 1.0f);
			if (rig::ReadModelAxes(view.charData, state.modelFwd, state.modelRight) != 1) {
				state.modelFwd[0] = 0.0f;
				state.modelFwd[1] = 1.0f;
				state.modelFwd[2] = 0.0f;
				state.modelRight[0] = 1.0f;
				state.modelRight[1] = 0.0f;
				state.modelRight[2] = 0.0f;
			}
			const float invWorldScale = 1.0f / RE::bhkWorld::GetWorldScale();
			for (int i = 0; i < view.legCount; ++i) {
				auto&       leg = state.legs[i];
				const auto& slot = view.legs[i];
				leg.hip = slot.hipIndex;
				leg.knee = slot.kneeIndex;
				leg.ankle = slot.ankleIndex;
				leg.ankleName = slot.ankleBone;

				// native driver infos may author heights in havok units; pose space is game units
				float legScale = 1.0f;
				if (slot.raisedHeight > slot.plantedHeight && std::fabs(slot.plantedHeight) < 2.0f &&
					std::fabs(slot.raisedHeight) < 2.5f) {
					legScale = invWorldScale;
				}
				leg.plantedHeight = slot.plantedHeight * legScale;
				leg.raisedHeight = slot.raisedHeight * legScale;
				// authored ankle travel clamps; without them, actor-position-raised gear
				// (high heels) makes the solver stretch the legs down to the true ground
				leg.minAnkleHeight = slot.minAnkleHeight * legScale;
				leg.maxAnkleHeight = slot.maxAnkleHeight * legScale;
				if (!(leg.maxAnkleHeight > leg.minAnkleHeight) ||
					leg.minAnkleHeight > leg.plantedHeight || leg.maxAnkleHeight < leg.raisedHeight) {
					leg.minAnkleHeight = leg.plantedHeight - kMaxCorrection;
					leg.maxAnkleHeight = leg.plantedHeight + kMaxCorrection;
				}

				// the driver-info knee axis is extend-positive (havok convention); this solver
				// bends flex-positive around thigh-cross-shin, so seed with the negated axis
				float axis[3] = { -slot.kneeAxis[0], -slot.kneeAxis[1], -slot.kneeAxis[2] };
				if (Q3Normalize(axis)) {
					leg.kneeAxisLocal[0] = axis[0];
					leg.kneeAxisLocal[1] = axis[1];
					leg.kneeAxisLocal[2] = axis[2];
					leg.hasKneeAxis = true;
				}

				if (a_opts.debugLogging) {
					logger::info(
						"[legik] {} leg{}: '{}'->'{}'->'{}' (idx {}/{}/{}) planted={:.2f} raised={:.2f} axis=({:.2f},{:.2f},{:.2f}) scale={:.2f}",
						util::ActorLabel(a_actor), i, slot.hipBone, slot.kneeBone, slot.ankleBone,
						leg.hip, leg.knee, leg.ankle, leg.plantedHeight, leg.raisedHeight,
						leg.kneeAxisLocal[0], leg.kneeAxisLocal[1], leg.kneeAxisLocal[2], legScale);
				}
			}
			if (a_opts.debugLogging) {
				logger::info("[legik] {} driver: quadNarrow={} fwdFrac={:.2f} sideFrac={:.2f}",
					util::ActorLabel(a_actor), state.quadNarrow, state.fwdAlignFraction, state.sideAlignFraction);
			}
			state.ready = true;
		}

		float dt = RE::GetSecondsSinceLastFrame();
		if (!(dt > 0.0f) || dt > 0.1f) {
			dt = 0.016f;
		}

		// the actor's own filter group so its rays never hit its own body
		// (a quadruped's ankle ray starts above its torso)
		RE::CFilter selfFilter;
		a_actor->GetCollisionFilterInfo(selfFilter);
		const std::uint32_t rayFilter = selfFilter.filter;
		const float blend = 1.0f - std::exp(-dt / (std::max(a_opts.solverRaiseMs, 1.0f) * 0.001f));
		const float actorZ = a_actor->GetPosition().z;

		LegJob jobs[rig::kMaxLegs];
		int    jobCount = 0;
		float  liftArr[rig::kMaxLegs] = {};
		bool   validArr[rig::kMaxLegs] = {};
		float  minLift = 0.0f;

		bool probe = a_opts.debugLogging && isPlayer;
		if (a_opts.debugLogging && !isPlayer && state.legCount > 2 && now - state.lastProbe > 240) {
			state.lastProbe = now;
			probe = true;
		}
		std::string trace;

		for (int i = 0; i < state.legCount; ++i) {
			auto& leg = state.legs[i];
			if (leg.ankleName.empty()) {
				continue;
			}
			auto* ankle = root->GetObjectByName(leg.ankleName);
			if (!ankle) {
				continue;
			}

			if (!leg.toeChecked) {
				leg.toeChecked = true;
				RE::NiPoint3 toe;
				if (mesh::FindToePoint(root, ankle, toe)) {
					leg.toeOffset[0] = toe.x;
					leg.toeOffset[1] = toe.y;
					leg.toeOffset[2] = toe.z;
					leg.hasToe = true;
				}
			}

			// cast from the animation's ankle position, never the post-IK one (feedback loops)
			RE::NiPoint3 rayOrigin = ankle->world.translate;
			if (leg.animZFresh) {
				const float        s = root->world.scale;
				const RE::NiPoint3 animLocal{ leg.animPos[0] * s, leg.animPos[1] * s, leg.animPos[2] * s };
				rayOrigin = root->world.translate + vec::Rotate(root->world.rotate, animLocal);
			}
			const ground::Probe pa = ground::Cast(world, rayOrigin, 40.0f, 120.0f, rayFilter);
			bool  hit = pa.hit;
			float rayZ = pa.height;
			float rayNormal[3] = { pa.normal.x, pa.normal.y, pa.normal.z };

			// second ray under the toe; the higher surface wins (engine's dual-ray behavior)
			if (leg.hasToe && leg.animZFresh) {
				float toeDirMS[3];
				QRotate(leg.animRot, leg.toeOffset, toeDirMS);
				const float        s = root->world.scale;
				const RE::NiPoint3 toeLocal{ (leg.animPos[0] + toeDirMS[0]) * s,
					(leg.animPos[1] + toeDirMS[1]) * s, (leg.animPos[2] + toeDirMS[2]) * s };
				const RE::NiPoint3  toeOrigin = root->world.translate + vec::Rotate(root->world.rotate, toeLocal);
				const ground::Probe pt = ground::Cast(world, toeOrigin, 40.0f, 120.0f, rayFilter);
				if (pt.hit && pt.normal.z > 1e-3f) {
					// extrapolate the toe hit plane back to the ankle vertical
					const float planeZ = pt.height +
					                     (pt.normal.x * (toeOrigin.x - rayOrigin.x) +
					                      pt.normal.y * (toeOrigin.y - rayOrigin.y)) / pt.normal.z;
					if (!hit || planeZ > rayZ) {
						hit = true;
						rayZ = planeZ;
						rayNormal[0] = pt.normal.x;
						rayNormal[1] = pt.normal.y;
						rayNormal[2] = pt.normal.z;
					}
				}
			}

			float wanted = 0.0f;
			if (hit) {
				const float noise = std::max(a_opts.solverStepNoise, 0.5f);
				const int   confirm = static_cast<int>(std::clamp(a_opts.solverEdgeFrames, 1.0f, 20.0f));
				if (!leg.groundPrimed || std::fabs(rayZ - leg.groundZ) <= noise ||
					std::fabs(rayZ - leg.groundZ) > kTeleportUnits) {
					leg.groundZ = rayZ;
					leg.groundPrimed = true;
					leg.pendingCount = 0;
				} else if (leg.pendingCount > 0 && std::fabs(rayZ - leg.pendingZ) <= noise) {
					if (++leg.pendingCount >= confirm) {
						leg.groundZ = rayZ;
						leg.pendingCount = 0;
					}
				} else {
					leg.pendingZ = rayZ;
					leg.pendingCount = 1;
				}
				wanted = std::clamp(leg.groundZ - actorZ, -kMaxCorrection, kMaxCorrection);
				leg.groundNormal[0] = rayNormal[0];
				leg.groundNormal[1] = rayNormal[1];
				leg.groundNormal[2] = rayNormal[2];
				leg.groundXY[0] = rayOrigin.x;
				leg.groundXY[1] = rayOrigin.y;
				leg.hasGround = true;
			}
			if (!leg.primed || std::fabs(wanted - leg.offset) > kTeleportUnits) {
				leg.offset = wanted;
				leg.primed = true;
			} else {
				const float ms = wanted < leg.offset ? a_opts.solverLowerMs : a_opts.solverRaiseMs;
				leg.offset = SmoothStep(leg.offset, wanted, ms, dt);
			}

			const float refZ = leg.animZFresh ? leg.animPos[2] : (ankle->world.translate.z - actorZ);
			// fade by the leg's own planted/raised heights so every species keeps full
			// correction while the foot is down (human constants as the fallback)
			float rest = kRestLift;
			float fade = kFadeRange;
			if (leg.raisedHeight > leg.plantedHeight + 1.0f && std::fabs(leg.plantedHeight) < 200.0f) {
				rest = leg.plantedHeight;
				fade = std::max(leg.raisedHeight - leg.plantedHeight, kFadeRange);
			}
			const float weight = std::clamp(1.0f - (refZ - rest) / fade, 0.0f, 1.0f);
			const float lift = leg.offset * weight;

			float pitchWanted = 0.0f;
			if (leg.hasToe && hit) {
				// pitch the foot to the ground slope along the toe direction, from the measured
				// surface normal (the old toe-height probe read its own output back and twitched)
				float toeDirMS[3];
				QRotate(leg.animRot, leg.toeOffset, toeDirMS);
				const RE::NiPoint3 toeWorldDir = vec::Rotate(root->world.rotate,
					RE::NiPoint3{ toeDirMS[0], toeDirMS[1], toeDirMS[2] });
				float fwd[3] = { toeWorldDir.x, toeWorldDir.y, 0.0f };
				if (Q3Normalize(fwd) && rayNormal[2] > 0.1f) {
					pitchWanted = std::clamp(
						std::atan2(rayNormal[0] * fwd[0] + rayNormal[1] * fwd[1], rayNormal[2]),
						-kMaxPitch, kMaxPitch);
				}
			}
			leg.pitch += (pitchWanted * weight - leg.pitch) * blend;

			liftArr[i] = lift;
			validArr[i] = true;
			if (hit && lift < minLift) {
				minLift = lift;
			}

			if (probe) {
				trace += std::format(" | L{} dz={:+.2f} w={:.2f} lift={:+.2f} pitch={:+.2f}{}",
					i, leg.offset, weight, lift, leg.pitch, hit ? "" : " miss");
			}
		}

		const float wantedDrop = std::clamp(-minLift, 0.0f, kMaxPelvisDrop);
		state.pelvisDrop = SmoothStep(state.pelvisDrop, wantedDrop, a_opts.solverBodyMs, dt);
		if (state.pelvisDrop < 0.01f) {
			state.pelvisDrop = 0.0f;
		}
		const bool dropActive = state.pelvisDrop >= kMinPelvisDrop;

		for (int i = 0; i < state.legCount; ++i) {
			if (!validArr[i]) {
				continue;
			}
			auto&       leg = state.legs[i];
			const float lift = liftArr[i];
			LegJob job{};
			job.hip   = leg.hip;
			job.knee  = leg.knee;
			job.ankle = leg.ankle;
			job.lift  = lift;
			job.minAnkleH = leg.minAnkleHeight;
			job.maxAnkleH = leg.maxAnkleHeight;
			job.pitch = std::fabs(leg.pitch) >= kMinPitch ? leg.pitch : 0.0f;
			job.apply = !(std::fabs(lift) < kMinCorrection && std::fabs(job.pitch) < kMinPitch && !dropActive);
			job.toeDir[0] = leg.toeOffset[0];
			job.toeDir[1] = leg.toeOffset[1];
			job.toeDir[2] = leg.toeOffset[2];
			job.kneeAxisLocal[0] = leg.kneeAxisLocal[0];
			job.kneeAxisLocal[1] = leg.kneeAxisLocal[1];
			job.kneeAxisLocal[2] = leg.kneeAxisLocal[2];
			job.hasKneeAxis = leg.hasKneeAxis;
			job.legIndex = static_cast<std::int16_t>(i);
			jobs[jobCount++] = job;
		}

		int rc = 0;
		for (int i = 0; i < state.legCount; ++i) {
			state.legs[i].animZFresh = false;
		}
		AlignCtx align{};
		if (state.legCount > 2 && (state.fwdAlignFraction > 0.0f || state.sideAlignFraction > 0.0f)) {
			align.enabled = true;
			align.quadNarrow = state.quadNarrow;
			align.fwdFrac = state.fwdAlignFraction;
			align.sideFrac = state.sideAlignFraction;
			align.modelFwd[0] = state.modelFwd[0];
			align.modelFwd[1] = state.modelFwd[1];
			align.modelFwd[2] = state.modelFwd[2];
			align.modelRight[0] = state.modelRight[0];
			align.modelRight[1] = state.modelRight[1];
			align.modelRight[2] = state.modelRight[2];
			align.gain = 1.0f - std::exp(-dt / (std::max(a_opts.solverBodyMs, 1.0f) * 0.001f));
			align.alignQ[0] = state.alignQ[0];
			align.alignQ[1] = state.alignQ[1];
			align.alignQ[2] = state.alignQ[2];
			align.alignQ[3] = state.alignQ[3];
			align.count = state.legCount;
			align.haveData = true;
			for (int i = 0; i < state.legCount; ++i) {
				if (!state.legs[i].hasGround) {
					align.haveData = false;  // no contact data: the tilt eases back to level
				}
				align.pts[i][0] = state.legs[i].groundXY[0];
				align.pts[i][1] = state.legs[i].groundXY[1];
				align.pts[i][2] = state.legs[i].groundZ;
				align.normals[i][0] = state.legs[i].groundNormal[0];
				align.normals[i][1] = state.legs[i].groundNormal[1];
				align.normals[i][2] = state.legs[i].groundNormal[2];
			}
		}

		if (jobCount > 0) {
			rc = PoseIk(reinterpret_cast<std::uint64_t>(a_output),
				state.parents.data(), state.boneCount, jobs, jobCount,
				dropActive ? state.pelvisDrop : 0.0f,
				align.enabled ? &align : nullptr);
			if (rc >= 0) {
				for (int j = 0; j < jobCount; ++j) {
					const int li = jobs[j].legIndex;
					if (li >= 0 && li < state.legCount) {
						state.legs[li].animPos[0] = jobs[j].animPos[0];
						state.legs[li].animPos[1] = jobs[j].animPos[1];
						state.legs[li].animPos[2] = jobs[j].animPos[2];
						state.legs[li].animRot[0] = jobs[j].animRot[0];
						state.legs[li].animRot[1] = jobs[j].animRot[1];
						state.legs[li].animRot[2] = jobs[j].animRot[2];
						state.legs[li].animRot[3] = jobs[j].animRot[3];
						state.legs[li].animZFresh = true;
						state.legs[li].kneeAxisLocal[0] = jobs[j].kneeAxisLocal[0];
						state.legs[li].kneeAxisLocal[1] = jobs[j].kneeAxisLocal[1];
						state.legs[li].kneeAxisLocal[2] = jobs[j].kneeAxisLocal[2];
						state.legs[li].hasKneeAxis = jobs[j].hasKneeAxis;
					}
				}
				if (align.enabled) {
					state.alignQ[0] = align.alignQ[0];
					state.alignQ[1] = align.alignQ[1];
					state.alignQ[2] = align.alignQ[2];
					state.alignQ[3] = align.alignQ[3];
				}
			}
			if (rc == -3) {
				state.unusable = true;
				static std::atomic<bool> warned{ false };
				if (!warned.exchange(true)) {
					logger::warn("[legik] a graph's pose track doesn't match its skeleton ({} bones); leg solving skipped for it.",
						state.boneCount);
				}
			}
		}

		if (probe && !trace.empty()) {
			logger::info("[legik] {} rc={} drop={:.1f} align={}{}",
				util::ActorLabel(a_actor), rc, state.pelvisDrop, align.enabled, trace);
		}
	}
}

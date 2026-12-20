#pragma once

#include <cmath>

namespace FoS::vec
{
	inline RE::NiPoint3 Rotate(const RE::NiMatrix3& a_m, const RE::NiPoint3& a_v)
	{
		return {
			a_m.entry[0][0] * a_v.x + a_m.entry[0][1] * a_v.y + a_m.entry[0][2] * a_v.z,
			a_m.entry[1][0] * a_v.x + a_m.entry[1][1] * a_v.y + a_m.entry[1][2] * a_v.z,
			a_m.entry[2][0] * a_v.x + a_m.entry[2][1] * a_v.y + a_m.entry[2][2] * a_v.z,
		};
	}

	inline RE::NiPoint3 Unrotate(const RE::NiMatrix3& a_m, const RE::NiPoint3& a_v)
	{
		return {
			a_m.entry[0][0] * a_v.x + a_m.entry[1][0] * a_v.y + a_m.entry[2][0] * a_v.z,
			a_m.entry[0][1] * a_v.x + a_m.entry[1][1] * a_v.y + a_m.entry[2][1] * a_v.z,
			a_m.entry[0][2] * a_v.x + a_m.entry[1][2] * a_v.y + a_m.entry[2][2] * a_v.z,
		};
	}

	inline RE::NiPoint3 Cross(const RE::NiPoint3& a_a, const RE::NiPoint3& a_b)
	{
		return {
			a_a.y * a_b.z - a_a.z * a_b.y,
			a_a.z * a_b.x - a_a.x * a_b.z,
			a_a.x * a_b.y - a_a.y * a_b.x,
		};
	}

	inline float LengthSq(const RE::NiPoint3& a_v)
	{
		return a_v.x * a_v.x + a_v.y * a_v.y + a_v.z * a_v.z;
	}

	inline RE::NiMatrix3 Transposed(const RE::NiMatrix3& a_m)
	{
		RE::NiMatrix3 out;
		for (int r = 0; r < 3; ++r) {
			for (int c = 0; c < 3; ++c) {
				out.entry[r][c] = a_m.entry[c][r];
			}
		}
		return out;
	}

	inline RE::NiMatrix3 AxisAngle(const RE::NiPoint3& a_axis, float a_angle)
	{
		const float c = std::cos(a_angle);
		const float s = std::sin(a_angle);
		const float t = 1.0f - c;
		const float x = a_axis.x, y = a_axis.y, z = a_axis.z;

		RE::NiMatrix3 m;
		m.entry[0][0] = t * x * x + c;
		m.entry[0][1] = t * x * y - s * z;
		m.entry[0][2] = t * x * z + s * y;
		m.entry[1][0] = t * x * y + s * z;
		m.entry[1][1] = t * y * y + c;
		m.entry[1][2] = t * y * z - s * x;
		m.entry[2][0] = t * x * z - s * y;
		m.entry[2][1] = t * y * z + s * x;
		m.entry[2][2] = t * z * z + c;
		return m;
	}
}

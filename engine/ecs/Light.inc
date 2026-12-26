// Type, member, public name, panel, min, max, default. Shared by ECS, scene IO, Luau and Studio.
FIELD(glm::vec3, color, Color, 1, 0, 1, Rgb(0xffffff))
FIELD(float, range, Range, 1, .01, 1000, float(16))
FIELD(float, brightness, Brightness, 1, 0, 100, float(3))
FIELD(float, spotAngle, SpotAngle, 1, 1, 179, float(55))
FIELD(bool, enabled, Enabled, 1, 0, 1, true)

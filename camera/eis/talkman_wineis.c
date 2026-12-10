#include "talkman_wineis.h"

#include <math.h>
#include <string.h>

static const double identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
static const double q16 = 1.0 / 65536.0;

static int valid_window(const wineis_window *window)
{
    if (!window || window->count > WINEIS_MAX_SAMPLES ||
            window->end_ns <= window->start_ns) {
        return 0;
    }
    for (uint32_t i = 0; i < window->count; ++i) {
        if (i && (window->samples[i].ns <= window->samples[i-1].ns ||
                  window->samples[i].ns - window->samples[i-1].ns > INT32_MAX)) {
            return 0;
        }
        for (unsigned axis = 0; axis < 3; ++axis) {
            /* Limit numerical range outside any expected camera IMU signal. */
            if (window->samples[i].rate[axis] < -8388608 ||
                    window->samples[i].rate[axis] > 8388608) {
                return 0;
            }
        }
    }
    if (window->count < 2) {
        return 1;
    }
    return window->start_ns < window->samples[1].ns &&
           window->end_ns > window->samples[window->count-2].ns &&
           window->end_ns - window->start_ns <= INT32_MAX &&
           window->samples[1].ns - window->start_ns <= INT32_MAX &&
           window->end_ns - window->samples[window->count-2].ns <= INT32_MAX;
}

static int32_t as_signed(uint32_t value)
{
    return (int32_t)((int64_t)value - (value > INT32_MAX ? 4294967296LL : 0));
}

/* The ARM endpoint interpolator uses the low 32 bits of the product. */
static int32_t interpolate(const wineis_sample *a, const wineis_sample *b,
                           uint64_t ns, unsigned axis)
{
    const int32_t dt = (int32_t)(b->ns - a->ns);
    const int32_t offset = as_signed((uint32_t)(ns - a->ns));
    const uint32_t product = (uint32_t)offset * (uint32_t)(b->rate[axis] - a->rate[axis]);
    return a->rate[axis] + as_signed(product) / dt;
}

static void integrate_rs(const wineis_window *window, int32_t result[3])
{
    if (window->count == 1) {
        return;
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
        double integral = 0;
        for (uint32_t i = 0; i + 1 < window->count; ++i) {
            const wineis_sample *a = &window->samples[i], *b = a + 1;
            uint64_t start = a->ns, end = b->ns;
            int32_t left = a->rate[axis], right = b->rate[axis];
            if (i == 0) {
                left = interpolate(a, b, window->start_ns, axis);
                start = window->start_ns;
            } else if (i + 2 == window->count) {
                right = interpolate(a, b, window->end_ns, axis);
                end = window->end_ns;
            }
            integral += ((left + right) / 2) * ((double)(end - start) / 1e9);
        }
        result[axis] = (int32_t)integral;
    }
}

static void multiply_quaternion(const double a[4], const double b[4], double out[4])
{
    double q[4] = {
        a[0]*b[0] - a[1]*b[1] - a[2]*b[2] - a[3]*b[3],
        a[0]*b[1] + a[1]*b[0] + a[2]*b[3] - a[3]*b[2],
        a[0]*b[2] - a[1]*b[3] + a[2]*b[0] + a[3]*b[1],
        a[0]*b[3] + a[1]*b[2] - a[2]*b[1] + a[3]*b[0],
    };
    memcpy(out, q, sizeof(q));
}

static int32_t half_floor(int32_t value)
{
    return value / 2 - (value < 0 && value % 2 != 0);
}

static void integrate_3dr(wineis_state *state, const wineis_window *window, double q[4])
{
    wineis_sample samples[WINEIS_MAX_SAMPLES];
    const uint32_t last = window->count - 1;
    for (uint32_t i = 0; i <= last; ++i) {
        samples[i].ns = window->samples[i].ns;
        for (unsigned axis = 0; axis < 3; ++axis) {
            const double alpha = state->alpha + (axis == 2 ? .01 : 0);
            const int32_t rate = window->samples[i].rate[axis];
            state->bias[axis] = (int32_t)(rate * alpha + (1 - alpha) * state->bias[axis]);
            samples[i].rate[axis] = rate - state->bias[axis];
        }
    }
    if (last == 0) {
        return;
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
        samples[0].rate[axis] = interpolate(samples, samples + 1, window->start_ns, axis);
        samples[last].rate[axis] = interpolate(samples + last - 1, samples + last,
                                               window->end_ns, axis);
    }
    samples[0].ns = window->start_ns;
    samples[last].ns = window->end_ns;
    for (uint32_t i = last; i > 0; --i) {
        const double seconds = (double)(samples[i].ns - samples[i-1].ns) / 1e9;
        double sine[3], cosine[3];
        for (unsigned axis = 0; axis < 3; ++axis) {
            const int32_t half_angle_rate = half_floor(half_floor(
                    samples[i].rate[axis] + samples[i-1].rate[axis]));
            const double angle = (half_angle_rate * q16) * seconds;
            sine[axis] = sin(angle);
            cosine[axis] = cos(angle);
        }
        const double sx = sine[0], sy = sine[1], sz = sine[2];
        const double cx = cosine[0], cy = cosine[1], cz = cosine[2];
        const double step[4] = {
            (cy * cx) * cz + sz * (sy * sx),
            (cy * sx) * cz - (sy * cx) * sz,
            (cy * sx) * sz + (sy * cx) * cz,
            sz * (cy * cx) - (sy * sx) * cz,
        };
        multiply_quaternion(q, step, q);
        const double norm = sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
        for (unsigned axis = 0; axis < 4; ++axis) {
            q[axis] /= norm;
        }
    }
}

static void quaternion_fraction(double q[4], double fraction)
{
    const double theta = acos(fmin(1.0, fmax(-1.0, q[0])));
    double scale = fraction;
    double origin = 1 - fraction;
    if (theta >= 1e-6) {
        const double denom = sin(theta);
        scale = sin(theta * fraction) / denom;
        origin = sin(theta * (1 - fraction)) / denom;
    }
    q[0] = origin + q[0] * scale;
    for (unsigned axis = 1; axis < 4; ++axis) {
        q[axis] *= scale;
    }
}

static void rotation_matrix(const double q[4], double focal, double matrix[9])
{
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    matrix[0] = 2*w*w + 2*x*x - 1;
    matrix[1] = 2*x*y + 2*w*z;
    matrix[2] = (2*x*z - 2*w*y) / focal;
    matrix[3] = 2*x*y - 2*w*z;
    matrix[4] = 2*w*w + 2*y*y - 1;
    matrix[5] = (2*w*x + 2*y*z) / focal;
    matrix[6] = (2*w*y + 2*x*z) * focal;
    matrix[7] = (2*y*z - 2*w*x) * focal;
    matrix[8] = 2*w*w + 2*z*z - 1;
}

static void multiply_matrix(const double a[9], const double b[9], double out[9])
{
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned col = 0; col < 3; ++col) {
            out[3*row+col] = a[3*row] * b[col] + a[3*row+1] * b[col+3] +
                             a[3*row+2] * b[col+6];
        }
    }
}

static void measure_corners(const wineis_state *state, const double matrix[9],
                            double *max_x, double *max_y, double *in_x, double *in_y)
{
    const double half_w = state->input_width * .5, half_h = state->input_height * .5;
    *max_x = *max_y = *in_x = *in_y = 0;
    for (int sy = -1; sy <= 1; sy += 2) {
        for (int sx = -1; sx <= 1; sx += 2) {
            const double x = sx * half_w, y = sy * half_h;
            const double d = x * matrix[2] + y * matrix[5] + matrix[8];
            const double dx = (x * matrix[0] + y * matrix[3] + matrix[6]) / d - x;
            const double dy = (x * matrix[1] + y * matrix[4] + matrix[7]) / d - y;
            *max_x = fmax(*max_x, fabs(dx));
            *max_y = fmax(*max_y, fabs(dy));
            *in_x = fmax(*in_x, -sx * dx);
            *in_y = fmax(*in_y, -sy * dy);
        }
    }
}

static int output_matrix(const double a[9], double zoom, float out[9])
{
    const double x = a[0] * zoom, y = a[4] * zoom;
    const double cofactors[9] = {
        y*a[8] - a[5]*a[7], a[5]*a[6] - a[3]*a[8], a[3]*a[7] - y*a[6],
        a[2]*a[7] - a[1]*a[8], x*a[8] - a[2]*a[6], a[1]*a[6] - x*a[7],
        a[1]*a[5] - a[2]*y, a[2]*a[3] - x*a[5], x*y - a[1]*a[3]
    };
    const double det = x * cofactors[0] + a[1] * cofactors[1] + a[2] * cofactors[2];
    if (!isfinite(det) || fabs(det) < 1e-12) {
        return WINEIS_INVALID;
    }
    for (unsigned i = 0; i < 9; ++i) {
        out[i] = (float)(cofactors[i] / det);
    }
    return WINEIS_OK;
}

int wineis_init(wineis_state *state, uint32_t width, uint32_t height,
                uint32_t input_width, uint32_t input_height, double virtual_margin)
{
    if (!state || !width || !height || input_width <= width || input_height <= height ||
            !isfinite(virtual_margin) || virtual_margin < 0 || virtual_margin > 1) {
        return WINEIS_INVALID;
    }
    memset(state, 0, sizeof(*state));
    state->output_width = width;
    state->output_height = height;
    state->input_width = input_width;
    state->input_height = input_height;
    state->virtual_margin = virtual_margin;
    state->alpha = .05;
    state->motion = .01;
    state->orientation[0] = 1;
    memcpy(state->combined, identity, sizeof(identity));
    return WINEIS_OK;
}

int wineis_frame(wineis_state *state, uint32_t frame_id, float alpha_input,
                 const wineis_window *rs, const wineis_window *dr, wineis_result *result)
{
    if (!state || !state->output_width || !result || !valid_window(rs) || !valid_window(dr) ||
            !isfinite(alpha_input) || alpha_input > 1 || alpha_input < 0) {
        return WINEIS_INVALID;
    }
    if (!rs->count || !dr->count) {
        return WINEIS_MISSING_WINDOW;
    }
    memset(result, 0, sizeof(*result));
    const double width = state->output_width, height = state->output_height;
    const double dx = (state->input_width - width) * .5;
    const double dy = (state->input_height - height) * .5;
    const double physical = fmin(dx / width, dy / height);
    const double margin_scale = (physical + state->virtual_margin) / physical;
    const double zoom = 1.0 + 2.0 * state->virtual_margin;
    result->margin_x = dx * .5 * margin_scale;
    result->margin_y = dy * .5 * margin_scale;
    if (frame_id <= 15) {
        result->matrix[0] = result->matrix[4] = 1.f / (float)zoom;
        result->matrix[8] = 1.f;
        return WINEIS_OK;
    }

    integrate_rs(rs, result->rs_integral);
    float spread = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        int64_t sum = 0, squares = 0;
        for (uint32_t i = 0; i < dr->count; ++i) {
            const int64_t rate = dr->samples[i].rate[axis];
            sum += rate;
            squares += rate * rate;
        }
        const double mean = (double)(sum / dr->count);
        const int32_t sigma = (int32_t)sqrt((double)(squares / dr->count) - mean * mean);
        spread += sigma * (float)q16;
    }
    wineis_state next = *state;
    next.motion = .9 * state->motion + .1 * (spread / 3.f);
    result->frame_rotation[0] = 1;
    integrate_3dr(&next, dr, result->frame_rotation);

    if (next.motion >= .003) {
        const double size_scale = 1920.0 / width;
        const double rs_scale = 19.5 / size_scale;
        const double shift_x = (result->rs_integral[1] * q16 * 57.29577319531843) * rs_scale;
        const double shift_y = (result->rs_integral[0] * q16 * 57.29577319531843) * rs_scale;
        const double rs_matrix[9] = {
            1, 0, 0, -shift_x / height, 1 - shift_y / height, 0, 0, 0, 1
        };
        double q[4] = { result->frame_rotation[0], result->frame_rotation[1],
                       result->frame_rotation[2], result->frame_rotation[3] };
        const double retention = state->alpha < .015 ? .98 : .93;
        const double focal = 1755.0 / size_scale;
        const double narrow = .5;
        double rotation[9], candidate[9], inward_x, inward_y;
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            double applied[4];
            memcpy(applied, q, sizeof(applied));
            if (attempt) {
                quaternion_fraction(applied, narrow);
                result->narrowed = 1;
            }
            multiply_quaternion(state->orientation, applied, next.orientation);
            quaternion_fraction(next.orientation, retention);
            rotation_matrix(next.orientation, focal, rotation);
            multiply_matrix(rs_matrix, rotation, candidate);
            measure_corners(state, candidate, &next.corner_x, &next.corner_y, &inward_x, &inward_y);
            if (inward_x <= 2 * result->margin_x && inward_y <= 2 * result->margin_y) {
                memcpy(next.combined, candidate, sizeof(candidate));
                break;
            }
            if (attempt) {
                result->held = 1;
                for (unsigned axis = 0; axis < 3; ++axis) {
                    const int32_t last = dr->samples[dr->count-1].rate[axis];
                    next.bias[axis] = (int32_t)(last * narrow) - (int32_t)(next.bias[axis] * -.5);
                }
            }
        }
        next.have_corners = 1;
    } else {
        /* WinCore skips recomputing the corners on this branch. Retain the
         * previous measurements explicitly instead of reading stack residue. */
        result->stationary = 1;
    }

    const double minimum = alpha_input < .02f ? .001 : alpha_input * .05;
    const double decayed = state->alpha * .8;
    const double count = dr->count;
    if (next.have_corners && (next.corner_x >= result->margin_x || next.corner_y >= result->margin_y)) {
        const double overshoot = fmax((next.corner_x - result->margin_x) /
                                      ((count * result->margin_x) * 3.5),
                                      (next.corner_y - result->margin_y) /
                                      ((count * result->margin_y) * 3.5));
        const double limit = .5 / count;
        next.alpha = limit < fmax(decayed, fmax(overshoot, minimum))
                ? limit : fmax(decayed, fmax(overshoot, minimum));
    } else {
        next.alpha = fmax(minimum, decayed);
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (fabs(next.bias[axis] * q16) > .3490658888888889) {
            next.alpha = 2.5 / (count * 3.5);
            break;
        }
    }

    const int status = output_matrix(next.combined, zoom, result->matrix);
    if (!status) {
        *state = next;
    }
    return status;
}

int wineis_bounds(uint64_t timestamp_ns, uint32_t fps, float exposure_seconds,
                  uint64_t previous_3dr_end_ns, uint64_t bounds[4])
{
    if (!bounds || !fps || fps > 1000 || !isfinite(exposure_seconds) ||
            exposure_seconds < 0 || exposure_seconds > 1) {
        return WINEIS_INVALID;
    }
    const uint64_t period = 1000000000u / fps;
    const uint64_t half_exposure = (uint64_t)(exposure_seconds * 1e9f * .5f);
    if (timestamp_ns <= half_exposure + 15000000u || timestamp_ns > UINT64_MAX - period) {
        return WINEIS_INVALID;
    }
    bounds[0] = timestamp_ns - half_exposure;
    bounds[1] = bounds[0] + period;
    bounds[3] = (timestamp_ns + (period >> 1)) - half_exposure;
    bounds[2] = previous_3dr_end_ns && previous_3dr_end_ns <= bounds[3]
            ? previous_3dr_end_ns : bounds[3] - (period >> 1) - 15000000u;
    return WINEIS_OK;
}

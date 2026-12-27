// SPDX-License-Identifier: GPL-3.0-or-later
// Compile public C++ adapters with the same Windows SDK and runtime as the
// provider. There are no plugin registrations or load-time calls here.
#include <shvi/action_phase.hpp>
#include <shvi/aim_target.hpp>
#include <shvi/attached_burst.hpp>
#include <shvi/bone_sight.hpp>
#include <shvi/camera_view.h>
#include <shvi/clip_control.hpp>
#include <shvi/clip_reentry.hpp>
#include <shvi/force_space.hpp>
#include <shvi/frame_input.hpp>
#include <shvi/frame_wait.hpp>
#include <shvi/model_bounds.hpp>
#include <shvi/motion_feedback.hpp>
#include <shvi/motion_observation.hpp>
#include <shvi/motion_progress.hpp>
#include <shvi/pad_frame.hpp>
#include <shvi/ped_damage.hpp>
#include <shvi/phase_progress.hpp>
#include <shvi/surface_recheck.hpp>
#include <shvi/vehicle_observation.hpp>
#include <shvi/vehicle_surface.hpp>
#include <shvi/volume_contact.hpp>
#include <shvi/volume_query.hpp>
#include <shvi/volume_trace.hpp>
#include <shvi/world_probe.hpp>

#include <shvi/world_fx.hpp>

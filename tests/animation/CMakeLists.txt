# Skinned meshes drawn in a pose, on both backends.
poligon_add_render_test(skinning_render_test)
poligon_add_test(animation_archive_test)
# Root motion out of a joint or from keys, step by step, across loops and fades, in the archive; the player's state.
poligon_add_test(root_motion_test)
# Layers of the animation player: masks by joint, fades per layer, additive clips, their state.
poligon_add_test(animation_layers_test)

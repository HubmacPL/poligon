# The engine's layers, shared by check_layers.ps1 and check.ps1 -Quick.

# Area -> the areas its files may include (itself included).
$allowed = @{
    'core'      = @('core')
    'ecs'       = @('core', 'ecs')
    'render'    = @('core', 'render')
    'animation' = @('core', 'animation')
    'physics'   = @('core', 'physics')
    'audio'     = @('core', 'audio')
    'assets'    = @('core', 'render', 'animation', 'assets')
    'world'     = @('core', 'render', 'animation', 'assets', 'physics', 'world')
    'debug'     = @('core', 'render', 'ecs', 'debug')
    'ui'        = @('core', 'render', 'ui')
    'editor'    = @('core', 'ecs', 'render', 'animation', 'physics', 'audio', 'assets', 'world', 'debug', 'ui', 'scene', 'editor')
    'scene'     = @('core', 'ecs', 'render', 'animation', 'physics', 'audio', 'assets', 'world', 'debug', 'ui', 'scene')
}

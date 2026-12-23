// osgVerse scripting
if (typeof(Module) != "undefined") {
    Module.postRun = function() {
        let verse_executer = Module.cwrap("execute", "string", ["string", "string"], {async: true});
        async function loadOsgScene() {
            result = await verse_executer('list', '{"library": "osg", "class": "MatrixTransform"}');
            console.log(result);

            // Load the self-contained OSGB tile dataset preloaded under /assets/models/TileData
            result = await verse_executer('create', '{"type": "node", "uri": "/assets/models/TileData/Tile_1/Tile_1.osgb"}');
            console.log(result);
            result = await verse_executer('set', '{"object": "root", "method": "addChild", "properties": ["' + JSON.parse(result).value + '"]}');
            console.log(result);

            // TODO: simulate manipulator "HOME" to find the scene
            // TODO: other viewer / manipulator / intersection operations should also be scriptable!
        }
        loadOsgScene();
    };
}

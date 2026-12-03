import QtQuick

// Effect lights on a picture, or (with pool above 0) falling faintly on the
// plain background: see shaders/lit.frag. `area` is the item it covers and
// `viewport` places the lights on screen.
ShaderEffect {
    id: root
    property Item area: null
    property Item viewport: null
    property real pool: 0
    property variant source: null

    // Where each light is on this item, 0 to 1, and how far it reaches.
    function place(i) {
        var lights = app.effectLights
        if (!area || !viewport || i >= lights.length || area.width <= 0 || area.height <= 0)
            return Qt.vector4d(0, 0, 0, 0)
        var l = lights[i]
        var p = viewport.project(l.x, l.y, l.z)
        if (!p.ok)
            return Qt.vector4d(0, 0, 0, 0)
        var from = area.mapFromItem(viewport, p.x, p.y)
        var reach = l.radius * p.scale
        return Qt.vector4d(from.x / area.width, from.y / area.height, reach / area.width, reach / area.height)
    }
    function tint(i) {
        var lights = app.effectLights
        if (i >= lights.length)
            return Qt.vector4d(0, 0, 0, 0)
        return Qt.vector4d(lights[i].r, lights[i].g, lights[i].b, 0)
    }

    property vector4d light0: (app.effectLights, viewport ? viewport.unitScale : 0, area ? area.x + area.width : 0, place(0))
    property vector4d light1: (app.effectLights, viewport ? viewport.unitScale : 0, area ? area.x + area.width : 0, place(1))
    property vector4d light2: (app.effectLights, viewport ? viewport.unitScale : 0, area ? area.x + area.width : 0, place(2))
    property vector4d light3: (app.effectLights, viewport ? viewport.unitScale : 0, area ? area.x + area.width : 0, place(3))
    property vector4d color0: (app.effectLights, tint(0))
    property vector4d color1: (app.effectLights, tint(1))
    property vector4d color2: (app.effectLights, tint(2))
    property vector4d color3: (app.effectLights, tint(3))

    fragmentShader: pool > 0 ? "qrc:/shaders/pool.frag.qsb" : "qrc:/shaders/lit.frag.qsb"
}

import SwiftUI
import SceneKit
import AppKit

struct PreviewView: NSViewRepresentable {
    let model: PlateModel?
    let baseTopMM: Double     // height of the plate's top surface
    let emboss: Bool
    let shade: Bool           // false for handle models, which are turned over

    /// Holds one scene and one camera for the life of the window, so the viewing angle survives updates.
    final class Coordinator {
        var lastModel: ObjectIdentifier?
        var lastFlags = ""
        let scene = SCNScene()
        var plate: SCNNode?
        var camera: SCNNode?
        var framedRadius: CGFloat = 0
    }
    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeNSView(context: Context) -> SCNView {
        let v = SCNView()
        v.backgroundColor = NSColor(calibratedWhite: 0.12, alpha: 1)
        v.allowsCameraControl = true
        v.antialiasingMode = .multisampling4X
        v.autoenablesDefaultLighting = false
        let scene = context.coordinator.scene
        let key = SCNNode()
        key.light = SCNLight()
        key.light?.type = .directional
        key.light?.intensity = 900
        key.eulerAngles = SCNVector3(-CGFloat.pi / 3, CGFloat.pi / 5, 0)
        scene.rootNode.addChildNode(key)
        let fill = SCNNode()
        fill.light = SCNLight()
        fill.light?.type = .ambient
        fill.light?.intensity = 350
        scene.rootNode.addChildNode(fill)
        v.scene = scene
        return v
    }

    private func material(_ r: CGFloat, _ g: CGFloat, _ b: CGFloat) -> SCNMaterial {
        let mat = SCNMaterial()
        mat.diffuse.contents = NSColor(calibratedRed: r, green: g, blue: b, alpha: 1)
        mat.specular.contents = NSColor(calibratedWhite: 0.35, alpha: 1)
        mat.lightingModel = .blinn
        mat.isDoubleSided = true
        return mat
    }

    func updateNSView(_ view: SCNView, context: Context) {
        // Only rebuild when the model really changed, so typing in a field does not reset the camera.
        let id = model.map { ObjectIdentifier($0) }
        let flags = "\(baseTopMM)-\(emboss)-\(shade)"
        if id == context.coordinator.lastModel && flags == context.coordinator.lastFlags { return }
        context.coordinator.lastModel = id
        context.coordinator.lastFlags = flags

        let coord = context.coordinator
        coord.plate?.removeFromParentNode()
        coord.plate = nil
        if let m = model {
            let (pos, nrm) = m.flatBuffers()
            let count = pos.count / 3          // vertices
            let triCount = count / 3
            if triCount > 0 {
                // Sort triangles into three groups by the level of flat, upward-facing faces:
                //   0 = sand (plate surface, walls, everything else)
                //   1 = darker sand (cut-in recess floors, deboss)
                //   2 = lighter sand (raised artwork tops, emboss)
                var groups: [[UInt32]] = [[], [], []]
                let top = Float(baseTopMM)
                for t in 0..<triCount {
                    let o = t * 9
                    let z0 = pos[o + 2], z1 = pos[o + 5], z2 = pos[o + 8]
                    let flat = abs(z0 - z1) < 0.001 && abs(z1 - z2) < 0.001 && nrm[o + 2] > 0.99
                    var g = 0
                    if flat && shade {
                        if !emboss && z0 < top - 0.01 { g = 1 }
                        if emboss && z0 > top + 0.01 { g = 2 }
                    }
                    groups[g].append(UInt32(t * 3))
                    groups[g].append(UInt32(t * 3 + 1))
                    groups[g].append(UInt32(t * 3 + 2))
                }
                let mats: [SCNMaterial] = [
                    material(0.86, 0.62, 0.36),
                    material(0.52, 0.34, 0.16),
                    material(0.96, 0.78, 0.55)
                ]
                let posData = pos.withUnsafeBufferPointer { Data(buffer: $0) }
                let nrmData = nrm.withUnsafeBufferPointer { Data(buffer: $0) }
                let stride = MemoryLayout<Float>.size * 3
                let vSrc = SCNGeometrySource(data: posData, semantic: .vertex, vectorCount: count,
                                             usesFloatComponents: true, componentsPerVector: 3,
                                             bytesPerComponent: MemoryLayout<Float>.size, dataOffset: 0, dataStride: stride)
                let nSrc = SCNGeometrySource(data: nrmData, semantic: .normal, vectorCount: count,
                                             usesFloatComponents: true, componentsPerVector: 3,
                                             bytesPerComponent: MemoryLayout<Float>.size, dataOffset: 0, dataStride: stride)
                var elements: [SCNGeometryElement] = []
                var usedMats: [SCNMaterial] = []
                for gi in 0..<3 where !groups[gi].isEmpty {
                    let idxData = groups[gi].withUnsafeBufferPointer { Data(buffer: $0) }
                    elements.append(SCNGeometryElement(data: idxData, primitiveType: .triangles,
                                                       primitiveCount: groups[gi].count / 3,
                                                       bytesPerIndex: MemoryLayout<UInt32>.size))
                    usedMats.append(mats[gi])
                }
                let geo = SCNGeometry(sources: [vSrc, nSrc], elements: elements)
                geo.materials = usedMats
                let node = SCNNode(geometry: geo)
                // Center the model on its footprint
                let (minB, maxB) = node.boundingBox
                let cx = (minB.x + maxB.x) / 2, cy = (minB.y + maxB.y) / 2, cz = (minB.z + maxB.z) / 2
                node.pivot = SCNMatrix4MakeTranslation(cx, cy, cz)
                // Model is z-up, SceneKit is y-up: tip it so the plate lies flat.
                node.eulerAngles = SCNVector3(-CGFloat.pi / 2, 0, 0)
                coord.scene.rootNode.addChildNode(node)
                coord.plate = node

                let sx = maxB.x - minB.x, sy = maxB.y - minB.y, sz = maxB.z - minB.z
                let radius = max(sx, max(sy, sz))
                if let cam = coord.camera {
                    // Keep the viewing angle. Only change the distance when the plate size changed a lot.
                    if coord.framedRadius > 0 && abs(radius / coord.framedRadius - 1) > 0.25 {
                        let k = radius / coord.framedRadius
                        cam.position = SCNVector3(cam.position.x * k, cam.position.y * k, cam.position.z * k)
                        cam.camera?.zFar = Double(radius) * 50
                        coord.framedRadius = radius
                    }
                } else {
                    let cam = SCNNode()
                    cam.camera = SCNCamera()
                    cam.camera?.zNear = 1
                    cam.camera?.zFar = Double(radius) * 50
                    cam.position = SCNVector3(0, radius * 0.9, radius * 1.4)
                    cam.look(at: SCNVector3(0, 0, 0))
                    coord.scene.rootNode.addChildNode(cam)
                    view.pointOfView = cam
                    coord.camera = cam
                    coord.framedRadius = radius
                }
            }
        }
    }
}

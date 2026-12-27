import Foundation
// <- keyword.import

final class Store {
// <- keyword.modifier
//    ^ keyword.type
    private(set) var count = 0
    // <- keyword.modifier
    //      ^ keyword.modifier
    class func make() {}
    //    ^ keyword.function
    nonisolated(unsafe) var shared = 0
    // <- keyword
    //          ^ keyword.modifier
    lazy var cache = self.make()
    // <- keyword.modifier
    //               ^ variable.builtin

    init() {
    // <- constructor
        super.init()
        // <- variable.builtin
    }

    var total: Int {
        get { count }
        // <- keyword
        set { count = newValue }
        // <- keyword
    }
}

func run(_ items: [Int]) {
    for item in items { print(item) }
    // <- keyword.repeat
    //       ^ keyword.repeat
    let double = { x in x * 2 }
    //               ^ keyword.operator
    guard items is [Int] else { return }
    // <- keyword.conditional
    //          ^ keyword
    //                   ^ keyword
    //                          ^ keyword.return
    if let first = items.first as? Int {}
    // <- keyword.conditional
    //                         ^ keyword
    switch items.count {
    // <- keyword.conditional
    case 0:
    // <- keyword
        break
    default:
    // <- keyword
        break
        // <- keyword.repeat
    }
    do { try load() } catch { throw error }
    // <- keyword.exception
    //   ^ keyword.exception
    //                ^ keyword.exception
    //                        ^ keyword.exception
    let flags = (true, nil)
    //           ^ boolean
    //                 ^ constant.builtin
}

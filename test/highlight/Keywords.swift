actor Counter {}
// <- keyword.type

macro stringify<T>(_ value: T) -> (T, String) = #externalMacro(module: "M", type: "S")
// <- keyword.function

func pack<each T>(_ value: repeat each T) where repeat each T: Equatable {
//        ^ keyword
//                                 ^ keyword
//                                                       ^ keyword
    repeat print(each value)
    //           ^ keyword
}

struct Handle: ~Copyable {
    consuming func close() {
        discard self
        // <- keyword
    }
}

func move(_ value: [Int]) -> [Int] {
    let copied = copy value
    //           ^ keyword
    return consume value
    //     ^ keyword
}

let each = 1
//  ^ variable
let actor = 2
//  ^ variable

// Words that are keywords elsewhere, used as names
let copy = 1
//  ^ variable
let open = 2
//  ^ variable
let get = 3
//  ^ variable
let set = 4
//  ^ variable
let consume = 5
//  ^ variable
let package = 6
//  ^ variable

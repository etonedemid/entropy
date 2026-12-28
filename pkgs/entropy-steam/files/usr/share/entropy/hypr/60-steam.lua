-- Steam draws its own title bar and window buttons. Ours takes their place (docs/steam.md): the look hides Steam's
-- buttons when the title bar plugin is there. Menus and notices are not ordinary windows and stay bare.
if o then o.window({ class = "^steam$", title = "negative:^(notificationtoasts.*)?$" }, { tag = "+entropy-bar" }) end

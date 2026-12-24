# OkularInk: own icon names only, so that an installed Okular keeps its "okular" icon
ecm_install_icons( ICONS 16-apps-okularink.png  22-apps-okularink.png  24-apps-okularink.png  32-apps-okularink.png  44-apps-okularink.png  48-apps-okularink.png  64-apps-okularink.png  128-apps-okularink.png  256-apps-okularink.png  512-apps-okularink.png DESTINATION ${KDE_INSTALL_ICONDIR} THEME hicolor )
install(FILES okularink.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
install(FILES
    okularink-ballpoint.svg
    okularink-fountain.svg
    okularink-pencil.svg
    okularink-marker.svg
    okularink-highlighter.svg
    okularink-eraser.svg
    okularink-lasso.svg
    okularink-space.svg
    okularink-duplicate.svg
    okularink-thinner.svg
    okularink-thicker.svg
    okularink-note.svg
    DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/actions)
